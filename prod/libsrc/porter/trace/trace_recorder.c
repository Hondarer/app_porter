/**
 *******************************************************************************
 *  @file           trace_recorder.c
 *  @brief          通信記録の受付、専用ファイルと空き容量の定期確認、記録ファイルへの書き出しを実装します。
 *
 *  資源の所有は次のとおりです。\n
 *  通常は、potr_internal_trace_recorder_close() がトレースのスレッドの終了を待ってから recorder を解放します。\n
 *  終了を指示してから 1 秒たってもスレッドが終わらない場合に限り、close は recorder の所有をスレッドへ移して戻ります。
 *  所有を受け取ったスレッドは、診断出力へ出力せず、書き込みが戻った後に残りの記録を捨てて、recorder を自分で解放します。\n
 *  このとき close は、ライブラリへの参照を保持する見届け役のスレッドを作り、トレースのスレッドの終了を待たせます。
 *  利用側がライブラリをアンロードしても、トレースのスレッドが実行するコードは失われません。
 *  参照を保持するのは、スレッドを切り離した場合だけです。
 *
 *******************************************************************************
 */

#include <inttypes.h>
#include <string.h>

#include <cplat/base/error_message.h>
#include <cplat/base/macro.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/utc_time.h>
#include <cplat/crt/path.h>
#include <cplat/crt/stdlib.h>
#include <cplat/crt/string.h>
#include <cplat/sync/atomic.h>
#include <cplat/sync/sync.h>

#include <porter/porter_result.h>
#include <porter/potr_type_properties.h>
#include <porter/infra/potr_trace.h>
#include <porter/infra/time.h>
#include <porter/trace/trace_buffer.h>
#include <porter/trace/trace_file.h>
#include <porter/trace/trace_format.h>
#include <porter/trace/trace_monitor.h>
#include <porter/trace/trace_recorder.h>

/** 記録点が使う設定の印: 記録を受け付けている (停滞で受付を止め、欠落を数えている間を含む)。 */
#define CAPTURE_ACTIVE ((uint32_t)0x00000001U)

/** 記録点が使う設定の、詳細度の位置と幅。 */
#define CAPTURE_VERBOSITY_SHIFT 1
#define CAPTURE_VERBOSITY_MASK  ((uint32_t)0x3U)

/** 記録点が使う設定の印: 平文で記録する。 */
#define CAPTURE_PLAINTEXT ((uint32_t)0x00000008U)

/** 記録点が使う設定の、本文の保存を許可する種別の位置と幅。 */
#define CAPTURE_ALLOW_SHIFT 4
#define CAPTURE_ALLOW_MASK  ((uint32_t)0xFU)

/** 記録点が使う設定の、先頭から保存するバイト数の位置と幅 (最大 65,411 は 17 ビットに収まる)。 */
#define CAPTURE_HEAD_BYTES_SHIFT 8
#define CAPTURE_HEAD_BYTES_MASK  ((uint32_t)0x1FFFFU)

/** 書き出す記録がある間に、トレースのスレッドが次の記録を待つ時間 [ms]。 */
#define DRAIN_POLL_MILLISECONDS 10

/** close が、トレースのスレッドの終了を確かめ直す間隔 [ms]。単調時計の進みを、この間隔で読み直します。 */
#define CLOSE_POLL_MILLISECONDS 10

/** 1 秒のナノ秒数。 */
#define NANOSECONDS_PER_SECOND ((int64_t)1000000000)

/** 1 ミリ秒のナノ秒数。 */
#define NANOSECONDS_PER_MILLISECOND ((int64_t)1000000)

/** 診断出力へ残す OS の詳細の長さの上限 [byte] (NUL 終端を含む)。 */
#define DETAIL_TEXT_SIZE ((size_t)160U)

/** 未出力の記録を 1 回書き出した結果。 */
typedef enum drain_result
{
    DRAIN_EMPTY = 0,   /**< 未出力の記録がなくなった。 */
    DRAIN_YIELD = 1,   /**< 専用ファイルを確かめる時刻になったため、途中で戻った。 */
    DRAIN_ABORTED = 2, /**< 終了の指示を受けて、残りの記録を捨てた。 */
    DRAIN_FAILED = 3   /**< 出力障害で記録を止めた。 */
} drain_result;

/** 保存先の空き容量を調べた結果。 */
typedef enum free_space_state
{
    FREE_SPACE_ENOUGH = 0,  /**< 求める容量がある。空き容量を監視しない設定の場合を含む。 */
    FREE_SPACE_LOW = 1,     /**< 求める容量がない。 */
    FREE_SPACE_UNKNOWN = 2, /**< 空き容量を取得できない。 */
    FREE_SPACE_CLOSING = 3  /**< 調べている間に close が受付を終えた。結果は使わない。 */
} free_space_state;

/** 保存先と、その保存先で受け付けを始めた設定の世代の組。 */
typedef struct output_dir_entry
{
    struct output_dir_entry *next; /**< 次に新しい組。 */
    char *output_dir;              /**< 保存先 (所有)。 */
    uint32_t generation;           /**< この保存先で受け付けを始めた設定の世代。 */
    uint32_t pad;                  /**< 明示的アラインメントです。0 を指定します。 */
} output_dir_entry;

/** recorder の実体。 */
struct potr_internal_trace_recorder
{
    int64_t service_id;                  /**< サービス ID。 */
    potr_internal_trace_buffer buffer;   /**< 未出力の記録。 */
    potr_internal_trace_monitor monitor; /**< 専用ファイルの監視。トレースのスレッドだけが使う。 */
    potr_internal_trace_file file;       /**< 記録ファイル。トレースのスレッドだけが使う。 */
    cplat_local_lock *lock;              /**< wake_pending、thread_finished と、所有の移動を守るロック。 */
    cplat_condvar *wake;                 /**< トレースのスレッドを起こす条件変数。 */
    cplat_condvar *finished;             /**< トレースのスレッドの終了を close へ伝える条件変数。 */
    cplat_thread *thread;                /**< トレースのスレッド。 */
    cplat_atomic_i32 capture;            /**< 記録点が使う設定 (CAPTURE_* を詰めた値)。 */
    cplat_atomic_i32 exit_requested;     /**< close が受付を終えた。書き終えたら終了する。 */
    cplat_atomic_i32 abort_requested;    /**< close の期限が過ぎた。残りの記録を捨てて終了する。 */
    cplat_atomic_i32 abandoned;          /**< close が所有をスレッドへ移した。診断出力へ出力しない。 */
    int wake_pending;                    /**< 起こす要求が届いていれば 0 以外。 */
    int thread_finished;                 /**< トレースのスレッドが処理を終えていれば 0 以外。 */
    uint8_t service_type;                /**< 通信種別。 */
    uint8_t pad[3];                      /**< 明示的アラインメントです。0 を指定します。 */
    cplat_atomic_i32 request_resource_ready; /**< request_resource に、受け取られていない資源があれば 1。 */

    /** 相手への要求に使う資源の確保と解放の処理。用意しない場合は NULL。作成の後は変わらない。 */
    const potr_internal_trace_request_resource_ops *resource_ops;
    void *request_resource; /**< 受信スレッドが受け取っていない資源 (所有)。lock で守る。 */

    /* 以下は、作成の後はトレースのスレッドだけが読み書きする。 */
    uint8_t *batch;                  /**< 1 回の書き込みにまとめる領域 (所有)。 */
    size_t batch_capacity;           /**< batch の長さ [byte]。 */
    output_dir_entry *pending_dirs;  /**< まだ書き出しが届いていない保存先の列 (古い順、所有)。 */
    char *current_dir;               /**< 書き出し中の記録の保存先 (所有)。 */
    char *latest_dir;                /**< 最後に適用した保存先 (所有)。 */
    cplat_monotonic_time next_check; /**< 次に専用ファイルを確かめる時刻。 */
    uint64_t file_size_limit;        /**< ファイル 1 個の容量の上限 [byte]。 */
    uint64_t close_discarded;        /**< close の期限で捨てた記録の件数。 */
    uint32_t generations;            /**< 保存世代数。 */
    uint32_t current_generation;     /**< 書き出し中の記録の設定の世代。 */
    int recording;                   /**< 記録を受け付けている間は 0 以外。 */
    int stop_reason;                 /**< 書き終えた後にファイルを閉じる理由 (集計の理由)。なければ 0。 */
    int stopped_abnormally;          /**< 停滞、出力障害、設定の失敗、空き容量の不足で記録が止まっていれば 0 以外。 */
    int close_truncated;             /**< close の期限で打ち切った場合は 0 以外。 */
    int waiting_for_space;           /**< 空き容量の不足で記録を止め、戻るのを待っている間は 0 以外。 */
    int space_failure_reported;      /**< 空き容量を取得できないことを伝え済みであれば 0 以外。 */

    /** 最後に適用した設定の複製。専用ファイルが変わらなくても再開できるように持つ。output_dir は latest_dir を指す。 */
    potr_trace_service_config applied_config;
};

/**
 *  @brief          トレースのスレッドの本体です。
 *  @param[in,out]  arg  recorder。
 */
static void recorder_thread(void *arg);

/**
 *  @brief          専用ファイルを確かめ、結果を適用します。
 *  @param[in,out]  recorder  recorder。
 *  @param[in]      now       現在の単調時刻。
 */
static void check_config(potr_internal_trace_recorder *recorder, const cplat_monotonic_time *now);

/**
 *  @brief          専用ファイルの確認の結果に従って、記録の開始、設定の更新、停止を行います。
 *  @param[in,out]  recorder  recorder。
 *  @param[in]      result    確認の結果。
 */
static void apply_monitor_result(potr_internal_trace_recorder *recorder,
                                 const potr_internal_trace_monitor_result *result);

/**
 *  @brief          読み取った設定で記録を始めます。空き容量が下限を下回る場合は、始めずに戻るのを待ちます。
 *  @param[in,out]  recorder  recorder。
 *  @param[in]      config    適用する記録設定。
 */
static void start_recording(potr_internal_trace_recorder *recorder, const potr_trace_service_config *config);

/**
 *  @brief          空き容量が下限の 2 倍以上に戻っていれば、最後に適用した設定で記録を再開します。
 *  @param[in,out]  recorder  recorder。
 *
 *  空き容量の不足で止まっていない場合は何もしません。空き容量を取得できない場合は、停止を続けます。
 */
static void resume_recording(potr_internal_trace_recorder *recorder);

/**
 *  @brief          記録ファイルを作成して、記録の受付を始めます。作成できない場合は始めません。
 *  @param[in,out]  recorder  recorder。
 *  @param[in]      config    適用する記録設定。
 */
static void open_recording(potr_internal_trace_recorder *recorder, const potr_trace_service_config *config);

/**
 *  @brief          最後に適用した設定として、設定を複製して保持します。
 *  @param[in,out]  recorder  recorder。
 *  @param[in]      config    保持する記録設定。recorder が保持している設定も指定できます。
 *  @return         POTR_OK、または POTR_ERR_OUT_OF_MEMORY。保存先が変わらない場合は失敗しません。
 */
static int remember_config(potr_internal_trace_recorder *recorder, const potr_trace_service_config *config);

/**
 *  @brief          記録を始める前に、相手への要求に使う資源を確保します。
 *  @param[in,out]  recorder  recorder。
 *  @return         確保できた場合、すでに用意してある場合、用意しない構成の場合は POTR_OK。
 *                  確保できない場合は POTR_ERR_OUT_OF_MEMORY。
 */
static int prepare_request_resource(potr_internal_trace_recorder *recorder);

/**
 *  @brief          受信スレッドが受け取っていない、相手への要求に使う資源を解放します。
 *  @param[in,out]  recorder  recorder。
 */
static void discard_request_resource(potr_internal_trace_recorder *recorder);

/**
 *  @brief          記録中に読み取った設定を反映します。
 *  @param[in,out]  recorder  recorder。
 *  @param[in]      config    適用する記録設定。
 *
 *  保存先が変わった場合は、設定の世代を進めます。変更の前に受け付けた記録は、変更の前の保存先へ書き出します。
 */
static void update_recording(potr_internal_trace_recorder *recorder, const potr_trace_service_config *config);

/**
 *  @brief          記録を受け付けている間に空き容量を調べ、下限を下回っていれば受付を終えます。
 *  @param[in,out]  recorder  recorder。
 *
 *  記録を受け付けていない場合と、close が受付を終えた後は何もしません。\n
 *  空き容量を取得できない場合は、記録を続け、理由を診断出力に残します。
 */
static void check_free_space(potr_internal_trace_recorder *recorder);

/**
 *  @brief          最後に適用した保存先の空き容量を調べます。
 *  @param[in,out]  recorder       recorder。
 *  @param[in]      required_size  求める空き容量 [byte]。
 *  @param[out]     available_out  使える空き容量 [byte]。調べられなかった場合は 0。
 *  @param[out]     detail_out     取得に失敗した場合の詳細。
 *  @return         調べた結果。空き容量を監視しない設定の場合は、調べずに FREE_SPACE_ENOUGH。
 */
static free_space_state measure_free_space(potr_internal_trace_recorder *recorder, uint64_t required_size,
                                           uint64_t *available_out, cplat_error *detail_out);

/**
 *  @brief          空き容量が戻るのを待つ状態にします。
 *  @param[in,out]  recorder        recorder。
 *  @param[in]      outcome         診断出力に残す、記録の状態を示す語。
 *  @param[in]      available_size  使える空き容量 [byte]。
 *  @param[in]      was_waiting     すでに待っていた場合は 0 以外。診断出力に残しません。
 */
static void wait_for_space(potr_internal_trace_recorder *recorder, const char *outcome, uint64_t available_size,
                           int was_waiting);

/**
 *  @brief          新しい記録の受付を終えます。受付済みの記録は、書き終えた後にファイルを閉じます。
 *  @param[in,out]  recorder  recorder。
 *  @param[in]      reason    ファイルを閉じるときに残す集計の理由。
 */
static void request_stop(potr_internal_trace_recorder *recorder, int reason);

/**
 *  @brief          受付を終えた記録を最後まで書き出し、ファイルを閉じます。
 *  @param[in,out]  recorder  recorder。
 *  @return         書き終えて閉じた場合は 1、終了の指示で打ち切った場合は 0。
 */
static int flush_pending_stop(potr_internal_trace_recorder *recorder);

/**
 *  @brief          未出力の記録を、まとめる大きさごとに記録ファイルへ書き出します。
 *  @param[in,out]  recorder     recorder。
 *  @param[in]      allow_yield  専用ファイルを確かめる時刻になったら途中で戻る場合は 0 以外。
 *  @return         書き出しの結果。
 */
static drain_result drain(potr_internal_trace_recorder *recorder, int allow_yield);

/**
 *  @brief          まとめた記録を書き込む先の記録ファイルを用意します。
 *  @param[in,out]  recorder    recorder。
 *  @param[in]      generation  まとめた記録の設定の世代。
 *  @param[in]      size        書き込む長さ [byte]。
 *  @return         用意できた場合は 1、出力障害として記録を止めた場合は 0。
 *
 *  設定の世代が変わった場合は保存先を切り替え、容量の上限を超える場合は世代を切り替えます。
 */
static int prepare_output(potr_internal_trace_recorder *recorder, uint32_t generation, size_t size);

/**
 *  @brief          書き出す記録の保存先を、指定した設定の世代のものへ切り替えます。
 *  @param[in,out]  recorder    recorder。
 *  @param[in]      generation  設定の世代。
 */
static void switch_output_dir(potr_internal_trace_recorder *recorder, uint32_t generation);

/**
 *  @brief          次の世代の記録ファイルを作成します。
 *  @param[in,out]  recorder    recorder。
 *  @param[out]     detail_out  失敗の詳細。
 *  @return         POTR_OK、または失敗の結果コード。
 */
static int open_next_file(potr_internal_trace_recorder *recorder, cplat_error *detail_out);

/**
 *  @brief          受付を終えた記録を書き終えた後に、集計を残してファイルを閉じます。
 *  @param[in,out]  recorder  recorder。
 */
static void complete_stop(potr_internal_trace_recorder *recorder);

/**
 *  @brief          終了の指示を受けて、残りの記録を捨て、打ち切りの集計を残してファイルを閉じます。
 *  @param[in,out]  recorder  recorder。
 */
static void abort_pending(potr_internal_trace_recorder *recorder);

/**
 *  @brief          閉じる操作で記録を終えるときに、集計に残す理由を決めます。
 *  @param[in,out]  recorder  recorder。
 *  @param[in]      reason    停滞と空き容量の不足のどちらでも受付を止めていない場合の理由。
 *  @return         停滞で受付を止めた後であれば POTR_TRACE_SUMMARY_REASON_STALLED、空き容量の不足で受付を
 *                  止めた後であれば POTR_TRACE_SUMMARY_REASON_LOW_DISK_SPACE、それ以外は @p reason。
 */
static int close_reason(potr_internal_trace_recorder *recorder, int reason);

/**
 *  @brief          出力障害として記録を止めます。未出力の記録は捨て、欠落として扱います。
 *  @param[in,out]  recorder   recorder。
 *  @param[in]      operation  失敗した操作の名前。
 *  @param[in]      detail     失敗の詳細。
 */
static void fail_output(potr_internal_trace_recorder *recorder, const char *operation, const cplat_error *detail);

/**
 *  @brief          集計の記録を記録ファイルへ書き込みます。
 *  @param[in,out]  recorder   recorder。
 *  @param[in]      reason     集計を残す理由。
 *  @param[in]      dropped    欠落した記録の件数。
 *  @param[in]      discarded  捨てた記録の件数。
 *  @param[out]     detail_out 失敗の詳細。NULL 可。
 *  @return         POTR_OK、または POTR_ERR_IO。記録ファイルを開いていない場合は POTR_OK。
 */
static int write_summary(potr_internal_trace_recorder *recorder, int reason, uint64_t dropped, uint64_t discarded,
                         cplat_error *detail_out);

/**
 *  @brief          次の処理まで待ちます。起こす要求が届いていれば、待たずに戻ります。
 *  @param[in,out]  recorder  recorder。
 *  @param[in]      now       現在の単調時刻。
 */
static void wait_for_work(potr_internal_trace_recorder *recorder, const cplat_monotonic_time *now);

/**
 *  @brief          トレースのスレッドの終了を close へ伝えます。所有を受け取っている場合は recorder を解放します。
 *  @param[in,out]  recorder  recorder。呼び出しの後は参照できません。
 */
static void finish_thread(potr_internal_trace_recorder *recorder);

/**
 *  @brief          トレースのスレッドの終了を、単調時計で測った時間だけ待ちます。
 *  @param[in,out]  recorder      recorder。
 *  @param[in]      milliseconds  待つ時間 [ms]。
 *  @return         スレッドが処理を終えていれば 1、時間が過ぎた場合は 0。
 */
static int wait_thread_finished(potr_internal_trace_recorder *recorder, int milliseconds);

/**
 *  @brief          終わらないトレースのスレッドへ recorder の所有を移し、スレッドを切り離します。
 *  @param[in,out]  recorder  recorder。
 *  @return         所有を移した場合は 1。移す前にスレッドが処理を終えていた場合は 0 (呼び出し元が解放します)。
 */
static int abandon_to_thread(potr_internal_trace_recorder *recorder);

/**
 *  @brief          切り離したトレースのスレッドの終了を見届けます (ライブラリへの参照を保持するスレッドの本体)。
 *  @param[in,out]  arg  トレースのスレッドのハンドル。
 */
static void guardian_thread(void *arg);

static void destroy_recorder(potr_internal_trace_recorder *recorder);
static void free_pending_dirs(potr_internal_trace_recorder *recorder);
static uint64_t resume_threshold(uint64_t min_free_space);
static void report_space_failure(potr_internal_trace_recorder *recorder, const cplat_error *detail);
static void log_stall(const potr_internal_trace_recorder *recorder);
static int can_log(const potr_internal_trace_recorder *recorder);
static void store_capture(potr_internal_trace_recorder *recorder, const potr_trace_service_config *config);
static uint32_t saved_body_length(uint32_t capture, const potr_internal_trace_record *record);
static void describe_detail(char *text, const cplat_error *detail);
static void now_monotonic(cplat_monotonic_time *now_out);
static void now_utc(cplat_utc_time *now_out);
static int64_t elapsed_nanoseconds(const cplat_monotonic_time *from, const cplat_monotonic_time *to);
static void add_milliseconds(cplat_monotonic_time *time, int milliseconds);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_recorder_create(const char *trace_path, int64_t service_id, potr_type type,
                                        const potr_internal_trace_request_resource_ops *resource_ops,
                                        potr_internal_trace_recorder **recorder_out)
{
    potr_internal_trace_recorder *recorder;
    potr_internal_trace_monitor_result result;
    potr_trace_service_config defaults;
    cplat_monotonic_time now;
    cplat_utc_time opened_at;
    uint64_t buffer_limit;
    int suppress_capable;
    int ret;

    if (recorder_out != NULL)
    {
        *recorder_out = NULL;
    }

    if (trace_path == NULL || trace_path[0] == '\0' || recorder_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    recorder = (potr_internal_trace_recorder *)cplat_malloc_zerofill(sizeof(*recorder));
    if (recorder == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    recorder->service_id = service_id;
    recorder->service_type = (uint8_t)type;
    recorder->resource_ops = resource_ops;
    now_monotonic(&now);
    now_utc(&opened_at);

    ret = potr_internal_trace_monitor_init(&recorder->monitor, trace_path, service_id);

    if (ret == POTR_OK)
    {
        /*
         * サービスを開くときの読み込みである。未出力の記録に使うメモリの上限は、この結果で固定する。
         * 自分のサービスの項目を読み取れなかった場合は、既定値にする。
         */
        potr_internal_trace_monitor_check(&recorder->monitor, &now, NULL, &result);
        potr_internal_trace_config_init_defaults(&defaults);
        buffer_limit = (result.action == (int)POTR_TRACE_MONITOR_ACTION_APPLY) ? result.config.buffer_limit
                                                                               : defaults.buffer_limit;

        /* RAW モードは、データと逆向きの通知を持たないため、記録による送出の抑制の対象にしない。 */
        suppress_capable = !is_raw_type(type);
        ret = potr_internal_trace_buffer_init(&recorder->buffer, buffer_limit, suppress_capable);
    }

    if (ret == POTR_OK)
    {
        ret = potr_internal_trace_file_init(&recorder->file, service_id, &opened_at);
    }

    if (ret == POTR_OK &&
        (cplat_local_lock_create(&recorder->lock) != CPLAT_OK || cplat_condvar_create(&recorder->wake) != CPLAT_OK ||
         cplat_condvar_create(&recorder->finished) != CPLAT_OK))
    {
        ret = POTR_ERR_OUT_OF_MEMORY;
    }

    if (ret == POTR_OK)
    {
        recorder->batch_capacity = POTR_TRACE_RECORDER_WRITE_BATCH_SIZE;
        recorder->batch = (uint8_t *)cplat_malloc(recorder->batch_capacity);
        if (recorder->batch == NULL)
        {
            ret = POTR_ERR_OUT_OF_MEMORY;
        }
    }

    if (ret == POTR_OK)
    {
        /* スレッドを起動する前に適用するため、記録ファイルを作成できない理由も、サービスを開く間に残る。 */
        apply_monitor_result(recorder, &result);
        recorder->next_check = now;
        add_milliseconds(&recorder->next_check, POTR_TRACE_RECORDER_CHECK_MILLISECONDS);

        if (cplat_thread_create(&recorder->thread, recorder_thread, recorder) != CPLAT_OK)
        {
            recorder->thread = NULL;
            ret = POTR_ERR_UNKNOWN;
        }
    }

    if (ret != POTR_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "trace[service_id=%" PRId64 "]: cannot prepare the recorder (result=%d)",
                   service_id, ret);
        destroy_recorder(recorder);
        return ret;
    }

    *recorder_out = recorder;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_recorder_get_capture(const potr_internal_trace_recorder *recorder,
                                             potr_internal_trace_capture *capture_out)
{
    uint32_t capture;

    memset(capture_out, 0, sizeof(*capture_out));

    if (recorder == NULL)
    {
        return 0;
    }

    capture = (uint32_t)cplat_atomic_load_i32(&recorder->capture, CPLAT_MEMORY_ORDER_ACQUIRE);
    if ((capture & CAPTURE_ACTIVE) == 0U)
    {
        return 0;
    }

    capture_out->recording = 1;
    capture_out->verbosity = (potr_trace_verbosity)((capture >> CAPTURE_VERBOSITY_SHIFT) & CAPTURE_VERBOSITY_MASK);
    capture_out->head_size = (capture >> CAPTURE_HEAD_BYTES_SHIFT) & CAPTURE_HEAD_BYTES_MASK;
    capture_out->allow_body_types = (capture >> CAPTURE_ALLOW_SHIFT) & CAPTURE_ALLOW_MASK;
    capture_out->plaintext = ((capture & CAPTURE_PLAINTEXT) != 0U) ? 1 : 0;

    return 1;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_recorder_record(potr_internal_trace_recorder *recorder,
                                         const potr_internal_trace_record *record)
{
    uint8_t prefix[POTR_TRACE_FORMAT_PACKET_PREFIX_SIZE];
    uint8_t suffix[POTR_TRACE_FORMAT_PACKET_SUFFIX_MAX];
    potr_internal_trace_format_packet_info info;
    potr_internal_trace_buffer_part parts[3];
    uint32_t capture;
    int stalled = 0;

    if (recorder == NULL || record == NULL)
    {
        return;
    }

    /* 記録していない間は、ロックの取得も時刻の取得もせずに戻る (記録を使わない場合の通信の速さを保つ)。 */
    capture = (uint32_t)cplat_atomic_load_i32(&recorder->capture, CPLAT_MEMORY_ORDER_ACQUIRE);
    if ((capture & CAPTURE_ACTIVE) == 0U)
    {
        return;
    }

    memset(&info, 0, sizeof(info));
    info.service_id = recorder->service_id;
    info.service_type = recorder->service_type;
    info.body_saved_size = saved_body_length(capture, record);
    now_utc(&info.utc);
    now_monotonic(&info.monotonic);

    potr_internal_trace_format_write_packet_prefix(prefix, record, &info);
    parts[0].data = prefix;
    parts[0].size = sizeof(prefix);
    parts[1].data = record->body;
    parts[1].size = (size_t)info.body_saved_size;
    parts[2].data = suffix;
    parts[2].size = potr_internal_trace_format_write_packet_suffix(suffix, (size_t)info.body_saved_size);

    /* 積めなかった記録は保持領域が欠落として数えるため、積んだ結果は使わない。 */
    (void)potr_internal_trace_buffer_push(&recorder->buffer, parts, CPLAT_COUNTOF(parts), &info.monotonic, &stalled);

    if (stalled != 0)
    {
        log_stall(recorder);
    }
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_recorder_is_suppressing(const potr_internal_trace_recorder *recorder)
{
    if (recorder == NULL)
    {
        return 0;
    }

    return potr_internal_trace_buffer_is_suppressing(&recorder->buffer);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_recorder_poll(potr_internal_trace_recorder *recorder)
{
    cplat_monotonic_time now;

    /* 抑制していない間は、時刻の取得もせずに戻る (通信スレッドの周期処理の負担を避ける)。 */
    if (recorder == NULL || potr_internal_trace_buffer_is_suppressing(&recorder->buffer) == 0)
    {
        return;
    }

    now_monotonic(&now);

    if (potr_internal_trace_buffer_poll_stall(&recorder->buffer, &now) != 0)
    {
        log_stall(recorder);
    }
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_recorder_is_recording(const potr_internal_trace_recorder *recorder)
{
    if (recorder == NULL)
    {
        return 0;
    }

    return potr_internal_trace_buffer_is_accepting(&recorder->buffer);
}

/* Doxygen コメントは、宣言に記載 */

void *potr_internal_trace_recorder_take_request_resource(potr_internal_trace_recorder *recorder)
{
    void *resource;

    /* 受信スレッドの周期処理から呼ばれるため、資源がない間はロックを取得せずに戻る。 */
    if (recorder == NULL || cplat_atomic_load_i32(&recorder->request_resource_ready, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        return NULL;
    }

    cplat_local_lock_lock(recorder->lock, cplat_timespan_infinity());
    resource = recorder->request_resource;
    recorder->request_resource = NULL;
    cplat_atomic_store_i32(&recorder->request_resource_ready, 0, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_local_lock_unlock(recorder->lock);

    return resource;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_recorder_wake(potr_internal_trace_recorder *recorder)
{
    if (recorder == NULL)
    {
        return;
    }

    cplat_local_lock_lock(recorder->lock, cplat_timespan_infinity());
    recorder->wake_pending = 1;
    cplat_condvar_signal(recorder->wake);
    cplat_local_lock_unlock(recorder->lock);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_recorder_begin_close(potr_internal_trace_recorder *recorder)
{
    if (recorder == NULL)
    {
        return;
    }

    potr_internal_trace_buffer_set_closing(&recorder->buffer);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_recorder_close(potr_internal_trace_recorder *recorder)
{
    int64_t service_id;
    int finished;

    if (recorder == NULL)
    {
        return;
    }

    service_id = recorder->service_id;

    /*
     * 通信スレッドは停止済みである。新しい記録の受付を終え、受付済みの記録の書き出しを待つ。
     * トレースのスレッドが、専用ファイルの確認の結果から記録を始め直さないよう、終了の要求を先に立てる。
     */
    cplat_atomic_store_i32(&recorder->exit_requested, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_i32(&recorder->capture, 0, CPLAT_MEMORY_ORDER_RELEASE);
    potr_internal_trace_buffer_stop(&recorder->buffer);
    potr_internal_trace_recorder_wake(recorder);

    finished = wait_thread_finished(recorder, POTR_TRACE_RECORDER_CLOSE_DRAIN_MILLISECONDS);

    if (finished == 0)
    {
        /* 期限までに書き終わらない。書いている途中の書き込みの後で、残りの記録を捨てさせる。 */
        cplat_atomic_store_i32(&recorder->abort_requested, 1, CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_trace_recorder_wake(recorder);
        finished = wait_thread_finished(recorder, POTR_TRACE_RECORDER_CLOSE_JOIN_MILLISECONDS);
    }

    if (finished == 0 && abandon_to_thread(recorder) != 0)
    {
        /* recorder の所有はスレッドへ移った。ここから先は recorder を参照しない。 */
        return;
    }

    /* スレッドは処理を終えており、戻るだけである。終了を待ってから資源を解放する。 */
    if (cplat_thread_join(recorder->thread, cplat_timespan_infinity()) != CPLAT_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING, "trace[service_id=%" PRId64 "]: joining the trace thread failed",
                   service_id);
    }

    recorder->thread = NULL;

    if (recorder->close_truncated != 0)
    {
        /* 記録の終了の失敗は、診断出力だけに残す。サービスを閉じる操作の結果は変えない。 */
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "trace[service_id=%" PRId64 "]: records were not written within %d ms at close;"
                   " discarded %" PRIu64 " record(s)",
                   service_id, POTR_TRACE_RECORDER_CLOSE_DRAIN_MILLISECONDS, recorder->close_discarded);
    }

    destroy_recorder(recorder);
}

/* Doxygen コメントは、宣言に記載 */

static void recorder_thread(void *arg)
{
    potr_internal_trace_recorder *recorder = (potr_internal_trace_recorder *)arg;

    for (;;)
    {
        cplat_monotonic_time now;
        drain_result drained;
        int exiting;
        int mode = (int)POTR_TRACE_BUFFER_MODE_OFF;

        now_monotonic(&now);
        exiting = cplat_atomic_load_i32(&recorder->exit_requested, CPLAT_MEMORY_ORDER_ACQUIRE);

        if (exiting == 0 && elapsed_nanoseconds(&recorder->next_check, &now) >= 0)
        {
            check_config(recorder, &now);
            recorder->next_check = now;
            add_milliseconds(&recorder->next_check, POTR_TRACE_RECORDER_CHECK_MILLISECONDS);
        }

        /* 通信スレッドが停滞を検出して受付を止めた場合は、受付済みの記録を書き終えた後にファイルを閉じる。 */
        potr_internal_trace_buffer_get_state(&recorder->buffer, &mode, NULL, NULL);

        if (mode == (int)POTR_TRACE_BUFFER_MODE_HALTED && recorder->recording != 0)
        {
            recorder->recording = 0;
            recorder->stopped_abnormally = 1;
            recorder->stop_reason = (int)POTR_TRACE_SUMMARY_REASON_STALLED;
        }

        drained = drain(recorder, (exiting == 0) ? 1 : 0);
        if (drained == DRAIN_ABORTED)
        {
            break;
        }

        if (drained == DRAIN_EMPTY && recorder->stop_reason != 0)
        {
            complete_stop(recorder);
        }

        /* close が受付を終えた後は、新しい記録が積まれない。空になった時点で書き終えている。 */
        if (drained != DRAIN_YIELD && cplat_atomic_load_i32(&recorder->exit_requested, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
        {
            uint64_t record_count = 0U;

            potr_internal_trace_buffer_get_state(&recorder->buffer, NULL, NULL, &record_count);

            if (record_count == 0U)
            {
                recorder->stop_reason = close_reason(recorder, (int)POTR_TRACE_SUMMARY_REASON_CLOSED);
                complete_stop(recorder);
                break;
            }

            continue;
        }

        if (drained != DRAIN_YIELD)
        {
            wait_for_work(recorder, &now);
        }
    }

    finish_thread(recorder);
}

/* Doxygen コメントは、宣言に記載 */

static void check_config(potr_internal_trace_recorder *recorder, const cplat_monotonic_time *now)
{
    potr_internal_trace_monitor_result result;

    potr_internal_trace_monitor_check(&recorder->monitor, now, &recorder->abandoned, &result);

    /* 読み込みが戻らない間に close が受付を終えた場合は、読み取った設定を適用しない。 */
    if (cplat_atomic_load_i32(&recorder->exit_requested, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        return;
    }

    apply_monitor_result(recorder, &result);
}

/* Doxygen コメントは、宣言に記載 */

static void apply_monitor_result(potr_internal_trace_recorder *recorder,
                                 const potr_internal_trace_monitor_result *result)
{
    if (result->message[0] != '\0' && can_log(recorder) != 0)
    {
        POTR_TRACE((cplat_trace_level)result->message_level, "trace[service_id=%" PRId64 " config=%s]: %s",
                   recorder->service_id, recorder->monitor.path, result->message);
    }

    if (result->action == (int)POTR_TRACE_MONITOR_ACTION_STOP)
    {
        recorder->stopped_abnormally = 1;
        recorder->waiting_for_space = 0;

        if (recorder->recording != 0)
        {
            request_stop(recorder, (int)POTR_TRACE_SUMMARY_REASON_DISABLED);
        }
    }
    else if (result->action == (int)POTR_TRACE_MONITOR_ACTION_APPLY)
    {
        if (result->recording == 0)
        {
            /* 明示的な無効化には猶予を設けない。記録が止まっていた場合も、正しい設定に従った状態になる。 */
            recorder->stopped_abnormally = 0;
            recorder->waiting_for_space = 0;

            if (recorder->recording != 0)
            {
                request_stop(recorder, (int)POTR_TRACE_SUMMARY_REASON_DISABLED);
            }
        }
        else if (recorder->recording != 0)
        {
            update_recording(recorder, &result->config);
            check_free_space(recorder);
        }
        else
        {
            start_recording(recorder, &result->config);
        }
    }
    else
    {
        /* 求める動作がない場合は、直前の設定を維持し、空き容量だけを確かめる。 */
        if (recorder->recording != 0)
        {
            check_free_space(recorder);
        }
        else
        {
            resume_recording(recorder);
        }
    }
}

/* Doxygen コメントは、宣言に記載 */

static void start_recording(potr_internal_trace_recorder *recorder, const potr_trace_service_config *config)
{
    free_space_state state = FREE_SPACE_ENOUGH;
    cplat_error detail;
    uint64_t available_size = 0U;
    int was_waiting = recorder->waiting_for_space;

    /* 前の記録の書き出しが残っている場合は、先に書き終えてファイルを閉じる (前の保存先へ書くため)。 */
    if (flush_pending_stop(recorder) == 0)
    {
        return;
    }

    recorder->waiting_for_space = 0;
    cplat_error_clear(&detail);

    /* 設定を保持できない場合は、記録を始める処理も同じ理由で失敗し、その理由を診断出力に残す。 */
    if (remember_config(recorder, config) == POTR_OK)
    {
        state = measure_free_space(recorder, config->min_free_space, &available_size, &detail);
    }

    if (state == FREE_SPACE_CLOSING)
    {
        return;
    }

    if (state == FREE_SPACE_LOW)
    {
        wait_for_space(recorder, "not started", available_size, was_waiting);
        return;
    }

    open_recording(recorder, config);

    if (state == FREE_SPACE_UNKNOWN && recorder->recording != 0)
    {
        report_space_failure(recorder, &detail);
    }
}

/* Doxygen コメントは、宣言に記載 */

static void resume_recording(potr_internal_trace_recorder *recorder)
{
    cplat_error detail;
    uint64_t available_size = 0U;

    if (recorder->waiting_for_space == 0 ||
        measure_free_space(recorder, resume_threshold(recorder->applied_config.min_free_space), &available_size,
                           &detail) != FREE_SPACE_ENOUGH)
    {
        return;
    }

    /*
     * 停止の前に受け付けた記録が残っている場合は、先に書き終えてファイルを閉じる。
     * 書き終える前に出力障害が起きた場合は、出力障害による停止として扱い、再開しない。
     */
    if (flush_pending_stop(recorder) == 0 || recorder->waiting_for_space == 0)
    {
        return;
    }

    recorder->waiting_for_space = 0;
    open_recording(recorder, &recorder->applied_config);
}

/* Doxygen コメントは、宣言に記載 */

static void open_recording(potr_internal_trace_recorder *recorder, const potr_trace_service_config *config)
{
    cplat_error detail;
    char detail_text[DETAIL_TEXT_SIZE];
    char *output_dir;
    int resumed = recorder->stopped_abnormally;
    int ret;

    if (prepare_request_resource(recorder) != POTR_OK)
    {
        recorder->stopped_abnormally = 1;

        if (can_log(recorder) != 0)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                       "trace[service_id=%" PRId64 "]: recording is not started; cannot allocate the resource to"
                       " request suppression from the sender",
                       recorder->service_id);
        }

        return;
    }

    cplat_error_clear(&detail);
    output_dir = cplat_strdup(config->output_dir);
    ret = (output_dir != NULL) ? potr_internal_trace_buffer_start(&recorder->buffer) : POTR_ERR_OUT_OF_MEMORY;

    if (ret == POTR_OK)
    {
        free_pending_dirs(recorder);

        if (recorder->current_dir != NULL)
        {
            cplat_free(recorder->current_dir);
        }

        recorder->current_dir = output_dir;
        output_dir = NULL;
        recorder->current_generation = potr_internal_trace_buffer_advance_generation(&recorder->buffer);
        recorder->file_size_limit = config->file_size_limit;
        recorder->generations = config->generations;

        /* 記録ファイルを作成できない場合に記録を始めないよう、受付を始める前に作成する。 */
        ret = open_next_file(recorder, &detail);
    }

    if (ret == POTR_OK)
    {
        ret = remember_config(recorder, config);
    }

    if (output_dir != NULL)
    {
        cplat_free(output_dir);
    }

    if (ret != POTR_OK)
    {
        potr_internal_trace_buffer_stop(&recorder->buffer);
        discard_request_resource(recorder);

        /* 作成できたファイルが残っている場合は閉じる。記録を始めないため、閉じる処理の失敗は扱わない。 */
        (void)potr_internal_trace_file_close(&recorder->file, NULL);
        recorder->stopped_abnormally = 1;

        if (can_log(recorder) != 0)
        {
            describe_detail(detail_text, &detail);
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                       "trace[service_id=%" PRId64 "]: recording is not started; cannot create a trace file in '%s'"
                       " (result=%d, %s)",
                       recorder->service_id, config->output_dir, ret, detail_text);
        }

        return;
    }

    recorder->recording = 1;
    recorder->stop_reason = 0;
    recorder->stopped_abnormally = 0;
    store_capture(recorder, config);

    if (can_log(recorder) == 0)
    {
        return;
    }

    if (resumed != 0)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "trace[service_id=%" PRId64 "]: recording resumed (output_dir=%s)",
                   recorder->service_id, config->output_dir);
    }
    else
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "trace[service_id=%" PRId64 "]: recording started (output_dir=%s)",
                   recorder->service_id, config->output_dir);
    }
}

/* Doxygen コメントは、宣言に記載 */

static int remember_config(potr_internal_trace_recorder *recorder, const potr_trace_service_config *config)
{
    if (recorder->latest_dir == NULL || strcmp(recorder->latest_dir, config->output_dir) != 0)
    {
        char *output_dir = cplat_strdup(config->output_dir);

        if (output_dir == NULL)
        {
            return POTR_ERR_OUT_OF_MEMORY;
        }

        cplat_free(recorder->latest_dir);
        recorder->latest_dir = output_dir;
    }

    recorder->applied_config = *config;
    recorder->applied_config.output_dir = recorder->latest_dir;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

static int prepare_request_resource(potr_internal_trace_recorder *recorder)
{
    void *resource;

    /* 前の記録のときに用意した資源が受け取られていない場合は、その資源を使う。 */
    if (recorder->resource_ops == NULL ||
        cplat_atomic_load_i32(&recorder->request_resource_ready, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        return POTR_OK;
    }

    resource = recorder->resource_ops->create();
    if (resource == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    cplat_local_lock_lock(recorder->lock, cplat_timespan_infinity());
    recorder->request_resource = resource;
    cplat_atomic_store_i32(&recorder->request_resource_ready, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_local_lock_unlock(recorder->lock);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

static void discard_request_resource(potr_internal_trace_recorder *recorder)
{
    void *resource = potr_internal_trace_recorder_take_request_resource(recorder);

    if (resource != NULL)
    {
        recorder->resource_ops->destroy(resource);
    }
}

/* Doxygen コメントは、宣言に記載 */

static void update_recording(potr_internal_trace_recorder *recorder, const potr_trace_service_config *config)
{
    /* 容量の上限と保存世代数は、次の世代の切り替えから使う。 */
    recorder->file_size_limit = config->file_size_limit;
    recorder->generations = config->generations;

    if (strcmp(recorder->latest_dir, config->output_dir) != 0)
    {
        output_dir_entry *entry = (output_dir_entry *)cplat_malloc_zerofill(sizeof(*entry));
        char *output_dir = cplat_strdup(config->output_dir);

        if (entry == NULL || output_dir == NULL || remember_config(recorder, config) != POTR_OK)
        {
            cplat_error detail;

            /* 保存先を切り替えられないまま記録を続けると、変更の後の記録が前の保存先へ出る。記録を止める。 */
            cplat_free(entry);
            cplat_free(output_dir);
            cplat_error_clear(&detail);
            fail_output(recorder, "allocate memory for the new output_dir", &detail);
            return;
        }

        entry->output_dir = output_dir;

        /* 世代を進めた後に積まれる記録が、新しい保存先の記録になる。 */
        entry->generation = potr_internal_trace_buffer_advance_generation(&recorder->buffer);

        if (recorder->pending_dirs == NULL)
        {
            recorder->pending_dirs = entry;
        }
        else
        {
            output_dir_entry *tail = recorder->pending_dirs;

            while (tail->next != NULL)
            {
                tail = tail->next;
            }

            tail->next = entry;
        }
    }
    else
    {
        /* 保存先が変わらない場合は失敗しないため、戻り値は使わない。 */
        (void)remember_config(recorder, config);
    }

    store_capture(recorder, config);
}

/* Doxygen コメントは、宣言に記載 */

static void check_free_space(potr_internal_trace_recorder *recorder)
{
    free_space_state state;
    cplat_error detail;
    uint64_t available_size = 0U;

    /* 停滞で受付を止めた後は、停滞による停止として扱う (空き容量が戻っても再開しない)。 */
    if (recorder->recording == 0 || cplat_atomic_load_i32(&recorder->exit_requested, CPLAT_MEMORY_ORDER_ACQUIRE) != 0 ||
        potr_internal_trace_buffer_was_halted(&recorder->buffer) != 0)
    {
        return;
    }

    state = measure_free_space(recorder, recorder->applied_config.min_free_space, &available_size, &detail);

    if (state == FREE_SPACE_UNKNOWN)
    {
        report_space_failure(recorder, &detail);
        return;
    }

    if (state != FREE_SPACE_LOW)
    {
        return;
    }

    request_stop(recorder, (int)POTR_TRACE_SUMMARY_REASON_LOW_DISK_SPACE);

    /* 空き容量を調べている間に、通信スレッドが停滞を検出して受付を止めた場合。 */
    if (potr_internal_trace_buffer_was_halted(&recorder->buffer) != 0)
    {
        recorder->stopped_abnormally = 1;
        recorder->stop_reason = (int)POTR_TRACE_SUMMARY_REASON_STALLED;
        return;
    }

    wait_for_space(recorder, "stopped", available_size, 0);
}

/* Doxygen コメントは、宣言に記載 */

static free_space_state measure_free_space(potr_internal_trace_recorder *recorder, uint64_t required_size,
                                           uint64_t *available_out, cplat_error *detail_out)
{
    cplat_disk_space space;
    int ret;

    *available_out = 0U;
    cplat_error_clear(detail_out);

    if (recorder->applied_config.min_free_space == 0U)
    {
        return FREE_SPACE_ENOUGH;
    }

    ret = cplat_path_get_disk_space(recorder->latest_dir, &space, detail_out);

    if (cplat_atomic_load_i32(&recorder->exit_requested, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        return FREE_SPACE_CLOSING;
    }

    if (ret != CPLAT_OK)
    {
        return FREE_SPACE_UNKNOWN;
    }

    recorder->space_failure_reported = 0;
    *available_out = space.available_size;

    return (space.available_size < required_size) ? FREE_SPACE_LOW : FREE_SPACE_ENOUGH;
}

/* Doxygen コメントは、宣言に記載 */

static void wait_for_space(potr_internal_trace_recorder *recorder, const char *outcome, uint64_t available_size,
                           int was_waiting)
{
    const potr_trace_service_config *config = &recorder->applied_config;

    recorder->waiting_for_space = 1;
    recorder->stopped_abnormally = 1;

    if (was_waiting == 0 && can_log(recorder) != 0)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "trace[service_id=%" PRId64 "]: recording is %s; free space in '%s' is below min_free_space"
                   " (available=%" PRIu64 ", min_free_space=%" PRIu64 ", resumes at %" PRIu64 ")",
                   recorder->service_id, outcome, config->output_dir, available_size, config->min_free_space,
                   resume_threshold(config->min_free_space));
    }
}

/* Doxygen コメントは、宣言に記載 */

static void request_stop(potr_internal_trace_recorder *recorder, int reason)
{
    cplat_atomic_store_i32(&recorder->capture, 0, CPLAT_MEMORY_ORDER_RELEASE);
    potr_internal_trace_buffer_stop(&recorder->buffer);
    discard_request_resource(recorder);
    recorder->recording = 0;
    recorder->stop_reason = reason;
}

/* Doxygen コメントは、宣言に記載 */

static int flush_pending_stop(potr_internal_trace_recorder *recorder)
{
    drain_result drained;

    if (recorder->stop_reason == 0)
    {
        return 1;
    }

    drained = drain(recorder, 0);
    if (drained == DRAIN_ABORTED)
    {
        return 0;
    }

    if (drained == DRAIN_EMPTY)
    {
        complete_stop(recorder);
    }

    return 1;
}

/* Doxygen コメントは、宣言に記載 */

static drain_result drain(potr_internal_trace_recorder *recorder, int allow_yield)
{
    for (;;)
    {
        cplat_error detail;
        cplat_monotonic_time now;
        size_t bytes = 0U;
        uint64_t record_count = 0U;
        uint64_t dropped;
        uint32_t generation = 0U;
        int ret;

        /* 書き込みのたびに、終了の指示を確かめる。 */
        if (cplat_atomic_load_i32(&recorder->abort_requested, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
        {
            abort_pending(recorder);
            return DRAIN_ABORTED;
        }

        cplat_error_clear(&detail);
        ret = potr_internal_trace_buffer_peek(&recorder->buffer, recorder->batch, recorder->batch_capacity,
                                              POTR_TRACE_RECORDER_WRITE_BATCH_SIZE, &bytes, &record_count, &generation);
        if (ret == POTR_ERR_FULL)
        {
            /* 1 件でまとめる大きさを超える記録は、その 1 件だけで書く。領域をその記録の長さへ広げる。 */
            uint8_t *grown = (uint8_t *)cplat_realloc(recorder->batch, bytes, sizeof(uint8_t));

            if (grown == NULL)
            {
                fail_output(recorder, "allocate memory for a large record", &detail);
                return DRAIN_FAILED;
            }

            recorder->batch = grown;
            recorder->batch_capacity = bytes;
            continue;
        }

        if (record_count == 0U)
        {
            return DRAIN_EMPTY;
        }

        if (prepare_output(recorder, generation, bytes) == 0)
        {
            return DRAIN_FAILED;
        }

        /* 欠落は、欠落が起きた位置の近くに集計として残す。 */
        dropped = potr_internal_trace_buffer_take_dropped(&recorder->buffer);
        if (dropped > 0U)
        {
            ret = write_summary(recorder, (int)POTR_TRACE_SUMMARY_REASON_DROPPED, dropped, 0U, &detail);
            if (ret != POTR_OK)
            {
                fail_output(recorder, "write a summary to the trace file", &detail);
                return DRAIN_FAILED;
            }
        }

        ret = potr_internal_trace_file_write(&recorder->file, recorder->batch, bytes, &detail);
        if (ret != POTR_OK)
        {
            fail_output(recorder, "write to the trace file", &detail);
            return DRAIN_FAILED;
        }

        /* 書き込みが終わった時点で使用量を減らし、進捗の時刻を更新する。 */
        now_monotonic(&now);
        potr_internal_trace_buffer_consume(&recorder->buffer, record_count, &now);

        if (allow_yield != 0 && elapsed_nanoseconds(&recorder->next_check, &now) >= 0)
        {
            return DRAIN_YIELD;
        }
    }
}

/* Doxygen コメントは、宣言に記載 */

static int prepare_output(potr_internal_trace_recorder *recorder, uint32_t generation, size_t size)
{
    cplat_error detail;

    cplat_error_clear(&detail);

    if (generation != recorder->current_generation)
    {
        switch_output_dir(recorder, generation);
    }

    if (recorder->file.is_open != 0 &&
        potr_internal_trace_file_needs_rotation(&recorder->file, size, recorder->file_size_limit) == 0)
    {
        return 1;
    }

    /* 空き容量が下限を下回った場合は、受付だけを終える。受付済みの記録は、次のファイルに書き終える。 */
    check_free_space(recorder);

    if (recorder->current_dir == NULL || open_next_file(recorder, &detail) != POTR_OK)
    {
        fail_output(recorder, "create the next trace file", &detail);
        return 0;
    }

    return 1;
}

/* Doxygen コメントは、宣言に記載 */

static void switch_output_dir(potr_internal_trace_recorder *recorder, uint32_t generation)
{
    /* 指定の世代より古い組は、書き出す記録が残っていないため捨てる。 */
    while (recorder->pending_dirs != NULL)
    {
        output_dir_entry *entry = recorder->pending_dirs;

        recorder->pending_dirs = entry->next;

        if (entry->generation == generation)
        {
            if (recorder->current_dir != NULL)
            {
                cplat_free(recorder->current_dir);
            }

            /* 保存先の文字列の所有を、列から書き出し中の保存先へ移す。 */
            recorder->current_dir = entry->output_dir;
            cplat_free(entry);
            break;
        }

        cplat_free(entry->output_dir);
        cplat_free(entry);
    }

    recorder->current_generation = generation;

    /* 前の保存先のファイルを閉じる。次の書き込みで、新しい保存先に次の世代を作成する。閉じる処理の失敗は扱わない。 */
    (void)potr_internal_trace_file_close(&recorder->file, NULL);
}

/* Doxygen コメントは、宣言に記載 */

static int open_next_file(potr_internal_trace_recorder *recorder, cplat_error *detail_out)
{
    size_t remove_failures = 0U;
    int ret;

    ret = potr_internal_trace_file_open_next(&recorder->file, recorder->current_dir, recorder->file_size_limit,
                                             recorder->generations, &remove_failures, detail_out);

    if (remove_failures > 0U && can_log(recorder) != 0)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "trace[service_id=%" PRId64 "]: could not remove %zu old trace file(s) at rotation",
                   recorder->service_id, remove_failures);
    }

    return ret;
}

/* Doxygen コメントは、宣言に記載 */

static void complete_stop(potr_internal_trace_recorder *recorder)
{
    cplat_error detail;
    char detail_text[DETAIL_TEXT_SIZE];
    uint64_t dropped;
    int reason = recorder->stop_reason;
    int ret;

    cplat_error_clear(&detail);

    /* 停滞で受付を止めた場合は、ここまでの記録を欠落として数えている。数えるのを終えてから集計を取り出す。 */
    cplat_atomic_store_i32(&recorder->capture, 0, CPLAT_MEMORY_ORDER_RELEASE);
    potr_internal_trace_buffer_stop(&recorder->buffer);
    dropped = potr_internal_trace_buffer_take_dropped(&recorder->buffer);
    discard_request_resource(recorder);
    recorder->stop_reason = 0;
    recorder->recording = 0;

    if (recorder->file.is_open == 0)
    {
        return;
    }

    ret = write_summary(recorder, reason, dropped, 0U, &detail);
    if (ret == POTR_OK)
    {
        ret = potr_internal_trace_file_close(&recorder->file, &detail);
    }
    else
    {
        /* 集計を書けなかった理由を残すため、閉じる処理の失敗は扱わない。 */
        (void)potr_internal_trace_file_close(&recorder->file, NULL);
    }

    if (can_log(recorder) == 0)
    {
        return;
    }

    if (ret != POTR_OK)
    {
        describe_detail(detail_text, &detail);
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "trace[service_id=%" PRId64 "]: could not finish the trace file (dropped=%" PRIu64 ", %s)",
                   recorder->service_id, dropped, detail_text);
    }
    else if (reason == (int)POTR_TRACE_SUMMARY_REASON_STALLED)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "trace[service_id=%" PRId64 "]: accepted records were written after the stall and the trace file"
                   " was closed (dropped=%" PRIu64 ")",
                   recorder->service_id, dropped);
    }
    else
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                   "trace[service_id=%" PRId64 "]: recording stopped and the trace file was closed (dropped=%" PRIu64
                   ")",
                   recorder->service_id, dropped);
    }
}

/* Doxygen コメントは、宣言に記載 */

static void abort_pending(potr_internal_trace_recorder *recorder)
{
    uint64_t discarded;
    uint64_t dropped;
    int reason = close_reason(recorder, (int)POTR_TRACE_SUMMARY_REASON_CLOSE_DEADLINE);

    cplat_atomic_store_i32(&recorder->capture, 0, CPLAT_MEMORY_ORDER_RELEASE);
    potr_internal_trace_buffer_stop(&recorder->buffer);
    discarded = potr_internal_trace_buffer_discard_all(&recorder->buffer);
    dropped = potr_internal_trace_buffer_take_dropped(&recorder->buffer);
    recorder->recording = 0;
    recorder->stop_reason = 0;
    recorder->close_truncated = 1;
    recorder->close_discarded = discarded;

    /*
     * 捨てた件数と、記録が終わった理由を記録ファイルに残す。
     * 所有を受け取った後は診断出力へ出力できないため、書き込みと閉じる処理の失敗は扱わない。
     * 所有を受け取っていない場合の件数は、close がスレッドの終了を待った後に診断出力へ残す。
     */
    (void)write_summary(recorder, reason, dropped, discarded, NULL);
    (void)potr_internal_trace_file_close(&recorder->file, NULL);
}

/* Doxygen コメントは、宣言に記載 */

static int close_reason(potr_internal_trace_recorder *recorder, int reason)
{
    /* 受付を止めた理由を残す。閉じる操作は、すでに止まっている記録の後始末だけを行う。 */
    if (recorder->stop_reason == (int)POTR_TRACE_SUMMARY_REASON_STALLED ||
        recorder->stop_reason == (int)POTR_TRACE_SUMMARY_REASON_LOW_DISK_SPACE)
    {
        return recorder->stop_reason;
    }

    /* トレースのスレッドが停滞に気付く前に、close が受付を終えた場合も、先に起きた停滞を理由として残す。 */
    if (recorder->stop_reason == 0 && potr_internal_trace_buffer_was_halted(&recorder->buffer) != 0)
    {
        return (int)POTR_TRACE_SUMMARY_REASON_STALLED;
    }

    return reason;
}

/* Doxygen コメントは、宣言に記載 */

static void fail_output(potr_internal_trace_recorder *recorder, const char *operation, const cplat_error *detail)
{
    char detail_text[DETAIL_TEXT_SIZE];
    uint64_t discarded;
    uint64_t dropped;

    /* 記録だけを止める。通信は続き、通信の結果も変えない。 */
    cplat_atomic_store_i32(&recorder->capture, 0, CPLAT_MEMORY_ORDER_RELEASE);
    potr_internal_trace_buffer_stop(&recorder->buffer);
    discarded = potr_internal_trace_buffer_discard_all(&recorder->buffer);
    dropped = potr_internal_trace_buffer_take_dropped(&recorder->buffer);
    discard_request_resource(recorder);
    recorder->recording = 0;
    recorder->stop_reason = 0;
    recorder->stopped_abnormally = 1;
    recorder->waiting_for_space = 0;

    /* 出力できる場合に限り、記録にも集計を残す。出力障害の後であり、失敗しても扱いを変えない。 */
    (void)write_summary(recorder, (int)POTR_TRACE_SUMMARY_REASON_OUTPUT_FAILURE, dropped, discarded, NULL);
    (void)potr_internal_trace_file_close(&recorder->file, NULL);

    if (can_log(recorder) != 0)
    {
        describe_detail(detail_text, detail);
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "trace[service_id=%" PRId64 "]: recording is stopped; failed to %s (%s); dropped=%" PRIu64
                   " discarded=%" PRIu64,
                   recorder->service_id, operation, detail_text, dropped, discarded);
    }
}

/* Doxygen コメントは、宣言に記載 */

static int write_summary(potr_internal_trace_recorder *recorder, int reason, uint64_t dropped, uint64_t discarded,
                         cplat_error *detail_out)
{
    uint8_t block[POTR_TRACE_FORMAT_SUMMARY_BLOCK_SIZE];
    potr_internal_trace_format_summary summary;

    if (recorder->file.is_open == 0)
    {
        cplat_error_clear(detail_out);
        return POTR_OK;
    }

    memset(&summary, 0, sizeof(summary));
    summary.service_id = recorder->service_id;
    summary.reason = (uint8_t)reason;
    summary.dropped_count = dropped;
    summary.discarded_count = discarded;
    now_utc(&summary.utc);
    now_monotonic(&summary.monotonic);
    potr_internal_trace_format_write_summary(block, &summary);

    return potr_internal_trace_file_write(&recorder->file, block, sizeof(block), detail_out);
}

/* Doxygen コメントは、宣言に記載 */

static void wait_for_work(potr_internal_trace_recorder *recorder, const cplat_monotonic_time *now)
{
    int64_t milliseconds;

    if (recorder->recording != 0 || recorder->stop_reason != 0)
    {
        /* 記録が積まれるたびに起こすと通信スレッドの負担になるため、短い間隔で確かめ直す。 */
        milliseconds = DRAIN_POLL_MILLISECONDS;
    }
    else
    {
        /* 記録していない間は、専用ファイルを確かめる時刻まで待つ。 */
        milliseconds = elapsed_nanoseconds(now, &recorder->next_check) / NANOSECONDS_PER_MILLISECOND;

        if (milliseconds < 1)
        {
            milliseconds = 1;
        }
        else if (milliseconds > POTR_TRACE_RECORDER_CHECK_MILLISECONDS)
        {
            milliseconds = POTR_TRACE_RECORDER_CHECK_MILLISECONDS;
        }
        else
        {
            /* 範囲の内側の値は、そのまま使う。 */
        }
    }

    cplat_local_lock_lock(recorder->lock, cplat_timespan_infinity());

    if (recorder->wake_pending == 0)
    {
        /* 時間切れと通知のどちらで戻っても、呼び出し元が状態を確かめ直すため、戻り値は使わない。 */
        (void)cplat_condvar_wait(recorder->wake, recorder->lock,
                                 potr_internal_timespan_from_milliseconds(milliseconds));
    }

    recorder->wake_pending = 0;
    cplat_local_lock_unlock(recorder->lock);
}

/* Doxygen コメントは、宣言に記載 */

static void finish_thread(potr_internal_trace_recorder *recorder)
{
    int abandoned;

    cplat_local_lock_lock(recorder->lock, cplat_timespan_infinity());
    abandoned = cplat_atomic_load_i32(&recorder->abandoned, CPLAT_MEMORY_ORDER_ACQUIRE);

    if (abandoned == 0)
    {
        recorder->thread_finished = 1;
        cplat_condvar_broadcast(recorder->finished);
    }

    cplat_local_lock_unlock(recorder->lock);

    /* 所有を受け取っていない場合は、ロックを手放した時点で close が recorder を解放し得る。以後は参照しない。 */
    if (abandoned != 0)
    {
        destroy_recorder(recorder);
    }
}

/* Doxygen コメントは、宣言に記載 */

static int wait_thread_finished(potr_internal_trace_recorder *recorder, int milliseconds)
{
    cplat_monotonic_time start;
    int64_t limit = (int64_t)milliseconds * NANOSECONDS_PER_MILLISECOND;

    now_monotonic(&start);

    for (;;)
    {
        cplat_monotonic_time now;
        int finished;

        cplat_local_lock_lock(recorder->lock, cplat_timespan_infinity());

        if (recorder->thread_finished == 0)
        {
            /* 時間の経過は単調時計で測るため、短い間隔で待ち直して時刻を読み直す。戻り値は使わない。 */
            (void)cplat_condvar_wait(recorder->finished, recorder->lock,
                                     potr_internal_timespan_from_milliseconds(CLOSE_POLL_MILLISECONDS));
        }

        finished = recorder->thread_finished;
        cplat_local_lock_unlock(recorder->lock);

        if (finished != 0)
        {
            return 1;
        }

        now_monotonic(&now);

        if (elapsed_nanoseconds(&start, &now) >= limit)
        {
            return 0;
        }
    }
}

/* Doxygen コメントは、宣言に記載 */

static int abandon_to_thread(potr_internal_trace_recorder *recorder)
{
    cplat_thread *thread = recorder->thread;
    cplat_thread *guardian = NULL;
    int64_t service_id = recorder->service_id;
    size_t used = 0U;
    uint64_t record_count = 0U;

    potr_internal_trace_buffer_get_state(&recorder->buffer, NULL, &used, &record_count);

    cplat_local_lock_lock(recorder->lock, cplat_timespan_infinity());

    if (recorder->thread_finished != 0)
    {
        cplat_local_lock_unlock(recorder->lock);
        return 0;
    }

    /* 切り離した後のスレッドは診断出力へ出力しないため、切り離す前に未出力の状況を残す。 */
    POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
               "trace[service_id=%" PRId64 "]: the trace thread did not finish within %d ms after the deadline;"
               " detaching it with %" PRIu64 " unwritten record(s) (%zu byte(s))",
               service_id, POTR_TRACE_RECORDER_CLOSE_JOIN_MILLISECONDS, record_count, used);
    cplat_atomic_store_i32(&recorder->abandoned, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_local_lock_unlock(recorder->lock);

    /*
     * ここから先は recorder を参照しない。
     * 見届け役のスレッドは、自分が属するライブラリへの参照を保持し、トレースのスレッドの終了を待ってから終わる。
     * トレースのスレッドが残っている間に利用側がライブラリをアンロードしても、実行するコードは失われない。
     */
    if (cplat_thread_create_holding_module(&guardian, guardian_thread, thread) == CPLAT_OK)
    {
        cplat_thread_detach(guardian);
    }
    else
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "trace[service_id=%" PRId64 "]: cannot hold the library for the detached trace thread", service_id);
        cplat_thread_detach(thread);
    }

    return 1;
}

/* Doxygen コメントは、宣言に記載 */

static void guardian_thread(void *arg)
{
    /* 切り離した後は診断出力へ出力できないため、待機の失敗は扱わない。 */
    (void)cplat_thread_join((cplat_thread *)arg, cplat_timespan_infinity());
}

static void destroy_recorder(potr_internal_trace_recorder *recorder)
{
    discard_request_resource(recorder);
    potr_internal_trace_file_dispose(&recorder->file);
    potr_internal_trace_monitor_dispose(&recorder->monitor);
    potr_internal_trace_buffer_dispose(&recorder->buffer);
    free_pending_dirs(recorder);
    cplat_free(recorder->current_dir);
    cplat_free(recorder->latest_dir);
    cplat_free(recorder->batch);
    cplat_condvar_dispose(recorder->finished);
    cplat_condvar_dispose(recorder->wake);
    cplat_local_lock_dispose(recorder->lock);
    cplat_free(recorder);
}

static void free_pending_dirs(potr_internal_trace_recorder *recorder)
{
    while (recorder->pending_dirs != NULL)
    {
        output_dir_entry *entry = recorder->pending_dirs;

        recorder->pending_dirs = entry->next;
        cplat_free(entry->output_dir);
        cplat_free(entry);
    }
}

/* 記録を再開する空き容量を返す。下限の 2 倍が 64 ビットに収まらない場合は UINT64_MAX にする。 */
static uint64_t resume_threshold(uint64_t min_free_space)
{
    return (min_free_space > UINT64_MAX / 2U) ? UINT64_MAX : min_free_space * 2U;
}

/* 同じ失敗が続く間は、最初の 1 回だけ残す。取得できた時点で、次の失敗を残せるようにする。 */
static void report_space_failure(potr_internal_trace_recorder *recorder, const cplat_error *detail)
{
    char detail_text[DETAIL_TEXT_SIZE];

    if (recorder->space_failure_reported != 0)
    {
        return;
    }

    recorder->space_failure_reported = 1;

    if (can_log(recorder) != 0)
    {
        describe_detail(detail_text, detail);
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "trace[service_id=%" PRId64 "]: cannot get free space of '%s'; recording continues without the check"
                   " (%s)",
                   recorder->service_id, recorder->latest_dir, detail_text);
    }
}

static void log_stall(const potr_internal_trace_recorder *recorder)
{
    POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
               "trace[service_id=%" PRId64 "]: output made no progress for %d ms while suppressing;"
               " new records are no longer accepted and the suppression is released",
               recorder->service_id, POTR_TRACE_BUFFER_STALL_MILLISECONDS);
}

/* 切り離した後のスレッドは、プロセスの終了処理で解放され得る診断出力を使わない。 */
static int can_log(const potr_internal_trace_recorder *recorder)
{
    return (cplat_atomic_load_i32(&recorder->abandoned, CPLAT_MEMORY_ORDER_ACQUIRE) == 0) ? 1 : 0;
}

/* 記録点が 1 回の読み取りで矛盾のない設定を得られるよう、1 個の値に詰めて格納する。 */
static void store_capture(potr_internal_trace_recorder *recorder, const potr_trace_service_config *config)
{
    uint32_t capture = CAPTURE_ACTIVE;

    capture |= ((uint32_t)config->verbosity & CAPTURE_VERBOSITY_MASK) << CAPTURE_VERBOSITY_SHIFT;
    capture |= (config->allow_body_types & CAPTURE_ALLOW_MASK) << CAPTURE_ALLOW_SHIFT;
    capture |= (config->head_size & CAPTURE_HEAD_BYTES_MASK) << CAPTURE_HEAD_BYTES_SHIFT;

    if (config->plaintext != 0)
    {
        capture |= CAPTURE_PLAINTEXT;
    }

    cplat_atomic_store_i32(&recorder->capture, (int32_t)capture, CPLAT_MEMORY_ORDER_RELEASE);
}

/* 詳細度と、本文の保存を許可する種別から、保存する本文の長さを決める。 */
static uint32_t saved_body_length(uint32_t capture, const potr_internal_trace_record *record)
{
    uint32_t verbosity = (capture >> CAPTURE_VERBOSITY_SHIFT) & CAPTURE_VERBOSITY_MASK;
    uint32_t allow = (capture >> CAPTURE_ALLOW_SHIFT) & CAPTURE_ALLOW_MASK;
    uint32_t head_size = (capture >> CAPTURE_HEAD_BYTES_SHIFT) & CAPTURE_HEAD_BYTES_MASK;
    uint32_t required;
    size_t length = record->body_size;

    switch (record->body_kind)
    {
    case POTR_TRACE_BODY_KIND_DATA:
        required = 0U;
        break;
    case POTR_TRACE_BODY_KIND_PING:
        required = (uint32_t)POTR_TRACE_BODY_PING;
        break;
    case POTR_TRACE_BODY_KIND_REPORT:
        required = (uint32_t)POTR_TRACE_BODY_REPORT;
        break;
    case POTR_TRACE_BODY_KIND_FLOW_CONTROL:
        required = (uint32_t)POTR_TRACE_BODY_FLOW_CONTROL;
        break;
    case POTR_TRACE_BODY_KIND_HANDSHAKE:
        required = (uint32_t)POTR_TRACE_BODY_HANDSHAKE;
        break;
    default:
        /* KEY、種別が不明なパケット、検証に失敗した入力は、詳細度にかかわらず本文を残さない。 */
        return 0U;
    }

    if ((allow & required) != required || record->body == NULL || verbosity == (uint32_t)POTR_TRACE_VERBOSITY_METADATA)
    {
        return 0U;
    }

    if (verbosity == (uint32_t)POTR_TRACE_VERBOSITY_HEAD_N && length > (size_t)head_size)
    {
        length = (size_t)head_size;
    }

    /* 本文はパケットの最大長 (64 KiB 未満) に収まる。収まらない長さを渡された場合は、本文を残さない。 */
    if (length > (size_t)UINT16_MAX)
    {
        return 0U;
    }

    return (uint32_t)length;
}

static void describe_detail(char *text, const cplat_error *detail)
{
    if (cplat_error_message(text, DETAIL_TEXT_SIZE, detail) != CPLAT_OK)
    {
        text[0] = '\0';
    }
}

/* 時刻を取得できない場合は 0 にする。記録の時刻が 0 になるだけで、通信と記録の受付は続ける。 */
static void now_monotonic(cplat_monotonic_time *now_out)
{
    if (cplat_monotonic_time_now(now_out) != CPLAT_OK)
    {
        now_out->tv_sec = 0;
        now_out->tv_nsec = 0;
    }
}

static void now_utc(cplat_utc_time *now_out)
{
    if (cplat_utc_time_now(now_out) != CPLAT_OK)
    {
        now_out->tv_sec = 0;
        now_out->tv_nsec = 0;
    }
}

static int64_t elapsed_nanoseconds(const cplat_monotonic_time *from, const cplat_monotonic_time *to)
{
    return (to->tv_sec - from->tv_sec) * NANOSECONDS_PER_SECOND + (to->tv_nsec - from->tv_nsec);
}

static void add_milliseconds(cplat_monotonic_time *time, int milliseconds)
{
    int64_t nanoseconds = time->tv_nsec + (int64_t)milliseconds * NANOSECONDS_PER_MILLISECOND;

    time->tv_sec += nanoseconds / NANOSECONDS_PER_SECOND;
    time->tv_nsec = nanoseconds % NANOSECONDS_PER_SECOND;
}
