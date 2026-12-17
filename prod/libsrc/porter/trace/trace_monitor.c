/**
 *******************************************************************************
 *  @file           trace_monitor.c
 *  @brief          通信記録の専用ファイルを読み込み、変更と読み込みの失敗から記録の動作を決めます。
 *******************************************************************************
 */

#include <string.h>

#include <cJSON.h>
#include <cJSON_PatchCheck.h>

#include <cplat/base/error_message.h>
#include <cplat/crt/stdio.h>
#include <cplat/crt/stdlib.h>
#include <cplat/crt/string.h>
#include <cplat/trace/tracer.h>

#include <porter/porter_result.h>
#include <porter/protocol/config_document.h>
#include <porter/protocol/config_report.h>
#include <porter/trace/trace_monitor.h>

/** 猶予の時間 [ns]。 */
#define GRACE_NANOSECONDS ((int64_t)POTR_TRACE_MONITOR_GRACE_MILLISECONDS * (int64_t)1000000)

/** 1 秒のナノ秒数。 */
#define NANOSECONDS_PER_SECOND ((int64_t)1000000000)

/**
 *  失敗の理由の文の長さの上限 [byte] (NUL 終端を含む)。
 *
 *  本ファイルでは、文を組み立てる cplat_snprintf() の戻り値を使いません。
 *  文が領域に収まらない場合は空文字列になり、その文を診断出力へ残さないだけで、記録の動作の判定は変わらないためです。
 */
#define REASON_SIZE ((size_t)256U)

/** 専用ファイルを 1 回確かめて分かったこと。 */
typedef enum observation_kind
{
    OBSERVATION_ABANDONED = 0,    /**< 打ち切りの印が立ったため、判定しない。 */
    OBSERVATION_ABSENT = 1,       /**< 専用ファイルがない。 */
    OBSERVATION_UNCHANGED = 2,    /**< 最後に読んだ時点から変わっていない。 */
    OBSERVATION_READ_FAILURE = 3, /**< 権限の拒否など、読み込みに失敗した。 */
    OBSERVATION_INVALID = 4,      /**< 解析できない、または自分のサービスの記録設定に誤りがある。 */
    OBSERVATION_VALID = 5         /**< 正しい設定を読み取った。 */
} observation_kind;

/** 専用ファイルを 1 回確かめた結果。 */
typedef struct observation
{
    observation_kind kind;            /**< 分かったこと。 */
    int found;                        /**< VALID の場合に、自分のサービスの項目があれば 1。 */
    potr_trace_service_config config; /**< VALID の場合の記録設定。output_dir は使わない。 */
    char *output_dir;                 /**< VALID の場合の保存先の複製 (所有)。なければ NULL。 */
    char reason[REASON_SIZE];         /**< READ_FAILURE と INVALID の場合の理由。 */
} observation;

/**
 *  @brief          専用ファイルを開いて、変わっていれば読み直します。
 *  @param[in,out]  monitor    監視の状態。読み終えた場合は、更新時刻、サイズ、識別子の組を更新します。
 *  @param[in]      abandoned  打ち切りの印。NULL 可。
 *  @param[out]     observed   確かめた結果。
 */
static void observe(potr_internal_trace_monitor *monitor, const cplat_atomic_i32 *abandoned, observation *observed);

/**
 *  @brief          開いた専用ファイルの内容を終端まで読み取ります。
 *  @param[in,out]  file        読み取るファイル。
 *  @param[in]      size        開いた時点のサイズ [byte]。
 *  @param[out]     buf_out     読み取った内容 (NUL 終端付き)。呼び出し元が cplat_free() で解放します。
 *  @param[out]     used_out    読み取った長さ [byte]。
 *  @param[out]     detail_out  失敗の詳細。
 *  @return         POTR_OK、POTR_ERR_IO、または POTR_ERR_OUT_OF_MEMORY。
 */
static int read_content(cplat_file *file, size_t size, char **buf_out, size_t *used_out, cplat_error *detail_out);

/**
 *  @brief          読み取った内容を解析し、自分のサービスの記録設定を取り出します。
 *  @param[in]      monitor   監視の状態。
 *  @param[in]      buf       読み取った内容 (NUL 終端付き)。
 *  @param[in]      used      内容の長さ [byte]。
 *  @param[out]     observed  解析の結果 (VALID、INVALID、READ_FAILURE のいずれか)。
 */
static void parse_content(const potr_internal_trace_monitor *monitor, const char *buf, size_t used,
                          observation *observed);

/**
 *  @brief          最初の誤り 1 件を、理由の文として控えます (構成の誤りの報告先のコールバック)。
 *  @param[in]      issue      誤りの内容。
 *  @param[in,out]  user_data  理由の文の格納先 (REASON_SIZE バイトの領域)。
 */
static void capture_first_issue(const potr_config_issue *issue, void *user_data);

static void handle_absent(potr_internal_trace_monitor *monitor, const cplat_monotonic_time *now,
                          potr_internal_trace_monitor_result *result_out);
static void handle_read_failure(potr_internal_trace_monitor *monitor, const observation *observed,
                                potr_internal_trace_monitor_result *result_out);
static void handle_invalid(potr_internal_trace_monitor *monitor, const observation *observed,
                           const cplat_monotonic_time *now, potr_internal_trace_monitor_result *result_out);
static void handle_valid(potr_internal_trace_monitor *monitor, observation *observed,
                         potr_internal_trace_monitor_result *result_out);

/**
 *  @brief          一度読めた後の最初の失敗であれば、猶予を始めます。
 *  @param[in,out]  monitor  監視の状態。
 *  @param[in]      now      現在の単調時刻。
 *  @return         この呼び出しで猶予を始めた場合は 1、それ以外は 0。
 */
static int begin_grace(potr_internal_trace_monitor *monitor, const cplat_monotonic_time *now);

/**
 *  @brief          猶予の間に復旧しなかった場合に、記録の停止を求める結果にします。
 *  @param[in,out]  monitor     監視の状態。
 *  @param[in]      now         現在の単調時刻。
 *  @param[in,out]  result_out  確認の結果。期限を過ぎていれば、停止を求める内容で上書きします。
 */
static void expire_grace(potr_internal_trace_monitor *monitor, const cplat_monotonic_time *now,
                         potr_internal_trace_monitor_result *result_out);

static void describe_error(char *reason, const char *operation, const cplat_error *detail);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_monitor_init(potr_internal_trace_monitor *monitor, const char *trace_path, int64_t service_id)
{
    if (monitor == NULL || trace_path == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    memset(monitor, 0, sizeof(*monitor));
    monitor->service_id = service_id;
    monitor->status = (int)POTR_TRACE_MONITOR_STATUS_INITIAL;

    monitor->path = cplat_strdup(trace_path);
    if (monitor->path == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_monitor_dispose(potr_internal_trace_monitor *monitor)
{
    if (monitor == NULL)
    {
        return;
    }

    if (monitor->path != NULL)
    {
        cplat_free(monitor->path);
        monitor->path = NULL;
    }

    if (monitor->output_dir != NULL)
    {
        cplat_free(monitor->output_dir);
        monitor->output_dir = NULL;
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_monitor_check(potr_internal_trace_monitor *monitor, const cplat_monotonic_time *now,
                                       const cplat_atomic_i32 *abandoned,
                                       potr_internal_trace_monitor_result *result_out)
{
    observation observed;

    memset(result_out, 0, sizeof(*result_out));
    result_out->action = (int)POTR_TRACE_MONITOR_ACTION_NONE;
    potr_internal_trace_config_init_defaults(&result_out->config);

    observe(monitor, abandoned, &observed);

    /* 読み込みの失敗を繰り返し伝えないための印は、失敗以外を観測した時点で戻す。 */
    if (observed.kind != OBSERVATION_READ_FAILURE && observed.kind != OBSERVATION_ABANDONED)
    {
        monitor->read_failure_reported = 0;
    }

    switch (observed.kind)
    {
    case OBSERVATION_ABSENT:
        handle_absent(monitor, now, result_out);
        break;
    case OBSERVATION_UNCHANGED:
        expire_grace(monitor, now, result_out);
        break;
    case OBSERVATION_READ_FAILURE:
        handle_read_failure(monitor, &observed, result_out);
        break;
    case OBSERVATION_INVALID:
        handle_invalid(monitor, &observed, now, result_out);
        break;
    case OBSERVATION_VALID:
        handle_valid(monitor, &observed, result_out);
        break;
    case OBSERVATION_ABANDONED:
    default:
        break;
    }

    if (observed.output_dir != NULL)
    {
        cplat_free(observed.output_dir);
    }
}

/* Doxygen コメントは、宣言に記載 */

static void observe(potr_internal_trace_monitor *monitor, const cplat_atomic_i32 *abandoned, observation *observed)
{
    cplat_file file;
    cplat_error detail;
    cplat_file_id file_id;
    cplat_utc_time modified_at;
    size_t file_size = 0U;
    char *buf = NULL;
    size_t used = 0U;
    int ret;

    memset(observed, 0, sizeof(*observed));
    observed->kind = OBSERVATION_READ_FAILURE;
    cplat_error_clear(&detail);
    cplat_file_init(&file);
    memset(&file_id, 0, sizeof(file_id));
    memset(&modified_at, 0, sizeof(modified_at));

    /* cplat_file_open() は、Windows でも削除の共有を許可して開くため、ほかのプロセスによる置き換えを妨げない。 */
    ret = cplat_file_open(&file, monitor->path, CPLAT_FILE_OPEN_READ, &detail);

    if (abandoned != NULL && cplat_atomic_load_i32(abandoned, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        observed->kind = OBSERVATION_ABANDONED;
    }
    else if (ret != CPLAT_OK)
    {
        if (ret == CPLAT_ERR_NOT_FOUND || cplat_error_is(&detail, CPLAT_CAUSE_NOT_FOUND) != 0)
        {
            observed->kind = OBSERVATION_ABSENT;
        }
        else
        {
            describe_error(observed->reason, "open", &detail);
        }
    }
    else if (cplat_file_get_id(&file, &file_id, &detail) != CPLAT_OK ||
             cplat_file_get_modified_timestamp(&file, &modified_at, &detail) != CPLAT_OK ||
             cplat_file_get_size(&file, &file_size, &detail) != CPLAT_OK)
    {
        describe_error(observed->reason, "stat", &detail);
    }
    else if (monitor->has_signature != 0 && cplat_file_id_equals(&monitor->file_id, &file_id) != 0 &&
             monitor->modified_at.tv_sec == modified_at.tv_sec && monitor->modified_at.tv_nsec == modified_at.tv_nsec &&
             monitor->file_size == file_size)
    {
        observed->kind = OBSERVATION_UNCHANGED;
    }
    else
    {
        ret = read_content(&file, file_size, &buf, &used, &detail);

        if (abandoned != NULL && cplat_atomic_load_i32(abandoned, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
        {
            observed->kind = OBSERVATION_ABANDONED;
        }
        else if (ret == POTR_ERR_OUT_OF_MEMORY)
        {
            (void)cplat_snprintf(observed->reason, sizeof(observed->reason), "out of memory while reading the file");
        }
        else if (ret != POTR_OK)
        {
            describe_error(observed->reason, "read", &detail);
        }
        else
        {
            parse_content(monitor, buf, used, observed);

            /* 読み終えた内容だけを「最後に読んだ時点」とする。読み込みに失敗した場合は、次の確認で読み直す。 */
            if (observed->kind != OBSERVATION_READ_FAILURE)
            {
                monitor->file_id = file_id;
                monitor->modified_at = modified_at;
                monitor->file_size = file_size;
                monitor->has_signature = 1;
            }
        }
    }

    if (observed->kind == OBSERVATION_ABSENT || observed->kind == OBSERVATION_READ_FAILURE)
    {
        /* 次に読めた内容を、同じ組であっても「変わった」と扱うため、保持している組を捨てる。 */
        monitor->has_signature = 0;
    }

    if (buf != NULL)
    {
        cplat_free(buf);
    }

    /* 読み取り専用で開いたファイルであり、閉じる処理の失敗で判定を変えないため、戻り値は使わない。 */
    (void)cplat_file_close(&file, NULL);
}

/* Doxygen コメントは、宣言に記載 */

static int read_content(cplat_file *file, size_t size, char **buf_out, size_t *used_out, cplat_error *detail_out)
{
    char *buf;
    size_t used = 0U;

    *buf_out = NULL;
    *used_out = 0U;

    if (size == SIZE_MAX)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    buf = (char *)cplat_malloc(size + 1U);
    if (buf == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    /* 開いた時点のサイズまで読む。読み取りの途中で短くなった場合は、終端で止める。 */
    while (used < size)
    {
        size_t read_length = 0U;

        if (cplat_file_read(file, buf + used, size - used, &read_length, detail_out) != CPLAT_OK)
        {
            cplat_free(buf);
            return POTR_ERR_IO;
        }

        if (read_length == 0U)
        {
            break;
        }

        used += read_length;
    }

    buf[used] = '\0';
    *buf_out = buf;
    *used_out = used;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

static void parse_content(const potr_internal_trace_monitor *monitor, const char *buf, size_t used,
                          observation *observed)
{
    potr_internal_config_reporter reporter;
    cJSON *root = NULL;
    int found = 0;
    int ret;

    /* 切り離した後のスレッドが診断出力へ出力しないよう、誤りは診断出力へ直接出さずに、理由の文として控える。 */
    potr_internal_config_reporter_init(&reporter, monitor->path, capture_first_issue, observed->reason, 0);

    ret = potr_internal_config_document_parse(buf, used, &reporter, &root);
    if (ret == POTR_OK)
    {
        ret =
            potr_internal_trace_config_decode_service(root, monitor->service_id, &reporter, &observed->config, &found);
    }

    if (ret == POTR_OK && found != 0 && observed->config.output_dir != NULL)
    {
        observed->output_dir = cplat_strdup(observed->config.output_dir);
        if (observed->output_dir == NULL)
        {
            ret = POTR_ERR_OUT_OF_MEMORY;
        }
    }

    /* output_dir は解放する JSON ツリーの文字列を指すため、複製だけを残す。 */
    observed->config.output_dir = NULL;

    if (root != NULL)
    {
        cjson_app_cJSON_Delete(root);
    }

    if (ret == POTR_OK)
    {
        observed->kind = OBSERVATION_VALID;
        observed->found = found;
    }
    else if (ret == POTR_ERR_INVALID_CONFIG)
    {
        observed->kind = OBSERVATION_INVALID;
    }
    else
    {
        observed->kind = OBSERVATION_READ_FAILURE;
        (void)cplat_snprintf(observed->reason, sizeof(observed->reason), "out of memory while parsing the file");
    }
}

/* Doxygen コメントは、宣言に記載 */

static void capture_first_issue(const potr_config_issue *issue, void *user_data)
{
    char *reason = (char *)user_data;

    if (reason[0] != '\0')
    {
        return;
    }

    /* 利用者が書いたキーを含むパスは長さが決まらないため、桁数を限って REASON_SIZE に収める。 */
    if (issue->line != 0U)
    {
        /* 文字列の大きさの例外: capacity-constant - reason は引数のポインターで、配列の大きさを sizeof で求められない。 */
        (void)cplat_snprintf(reason, REASON_SIZE, "%.120s (line %u, column %u)", issue->message,
                             (unsigned int)issue->line, (unsigned int)issue->column);
    }
    else
    {
        /* 文字列の大きさの例外: capacity-constant - reason は引数のポインターで、配列の大きさを sizeof で求められない。 */
        (void)cplat_snprintf(reason, REASON_SIZE, "%.120s at '%.100s'", issue->message, issue->key_path);
    }
}

static void handle_absent(potr_internal_trace_monitor *monitor, const cplat_monotonic_time *now,
                          potr_internal_trace_monitor_result *result_out)
{
    if (begin_grace(monitor, now) != 0)
    {
        result_out->message_level = (int)CPLAT_TRACE_LEVEL_WARNING;
        (void)cplat_snprintf(result_out->message, sizeof(result_out->message),
                             "the trace config file disappeared; keeping the previous settings for up to %d ms",
                             POTR_TRACE_MONITOR_GRACE_MILLISECONDS);
    }
    else if (monitor->status == (int)POTR_TRACE_MONITOR_STATUS_INVALID)
    {
        /* 直前の設定がないまま誤りのあるファイルが消えた状態は、開く時点でファイルがない場合と同じである。 */
        monitor->status = (int)POTR_TRACE_MONITOR_STATUS_INITIAL;
    }

    expire_grace(monitor, now, result_out);
}

static void handle_read_failure(potr_internal_trace_monitor *monitor, const observation *observed,
                                potr_internal_trace_monitor_result *result_out)
{
    /* 猶予を設けずに止める。同じ失敗が続く間は、最初の 1 回だけ伝える。 */
    if (monitor->read_failure_reported != 0)
    {
        return;
    }

    monitor->read_failure_reported = 1;
    monitor->status = (int)POTR_TRACE_MONITOR_STATUS_STOPPED;
    result_out->action = (int)POTR_TRACE_MONITOR_ACTION_STOP;
    result_out->message_level = (int)CPLAT_TRACE_LEVEL_ERROR;
    (void)cplat_snprintf(result_out->message, sizeof(result_out->message),
                         "cannot read the trace config file (%.200s); recording is stopped", observed->reason);
}

static void handle_invalid(potr_internal_trace_monitor *monitor, const observation *observed,
                           const cplat_monotonic_time *now, potr_internal_trace_monitor_result *result_out)
{
    if (begin_grace(monitor, now) != 0 || monitor->status == (int)POTR_TRACE_MONITOR_STATUS_GRACE)
    {
        result_out->message_level = (int)CPLAT_TRACE_LEVEL_WARNING;
        (void)cplat_snprintf(result_out->message, sizeof(result_out->message),
                             "the trace config file is invalid (%.200s); keeping the previous settings for up to %d ms"
                             " after the first failure",
                             observed->reason, POTR_TRACE_MONITOR_GRACE_MILLISECONDS);
        expire_grace(monitor, now, result_out);
        return;
    }

    if (monitor->status == (int)POTR_TRACE_MONITOR_STATUS_INITIAL)
    {
        monitor->status = (int)POTR_TRACE_MONITOR_STATUS_INVALID;
    }

    /* 直前の設定がないため、記録は始めない。内容が変わるたびに、理由を 1 回だけ伝える。 */
    result_out->message_level = (int)CPLAT_TRACE_LEVEL_ERROR;
    (void)cplat_snprintf(result_out->message, sizeof(result_out->message),
                         "the trace config file is invalid (%.200s); recording is not started", observed->reason);
}

static void handle_valid(potr_internal_trace_monitor *monitor, observation *observed,
                         potr_internal_trace_monitor_result *result_out)
{
    int recovered = (monitor->status != (int)POTR_TRACE_MONITOR_STATUS_INITIAL &&
                     monitor->status != (int)POTR_TRACE_MONITOR_STATUS_VALID)
                        ? 1
                        : 0;

    if (monitor->output_dir != NULL)
    {
        cplat_free(monitor->output_dir);
    }

    /* 保存先の文字列の所有を、確認の結果から監視の状態へ移す。 */
    monitor->output_dir = observed->output_dir;
    observed->output_dir = NULL;
    monitor->status = (int)POTR_TRACE_MONITOR_STATUS_VALID;

    result_out->action = (int)POTR_TRACE_MONITOR_ACTION_APPLY;
    result_out->config = observed->config;
    result_out->config.output_dir = monitor->output_dir;
    result_out->recording = (observed->found != 0 && observed->config.enabled != 0) ? 1 : 0;
    result_out->recovered = recovered;

    if (recovered != 0)
    {
        result_out->message_level = (int)CPLAT_TRACE_LEVEL_INFO;
        (void)cplat_snprintf(result_out->message, sizeof(result_out->message),
                             "the trace config file is readable again");
    }
}

/* Doxygen コメントは、宣言に記載 */

static int begin_grace(potr_internal_trace_monitor *monitor, const cplat_monotonic_time *now)
{
    if (monitor->status != (int)POTR_TRACE_MONITOR_STATUS_VALID)
    {
        return 0;
    }

    monitor->status = (int)POTR_TRACE_MONITOR_STATUS_GRACE;
    monitor->failed_at = *now;

    return 1;
}

/* Doxygen コメントは、宣言に記載 */

static void expire_grace(potr_internal_trace_monitor *monitor, const cplat_monotonic_time *now,
                         potr_internal_trace_monitor_result *result_out)
{
    int64_t elapsed;

    if (monitor->status != (int)POTR_TRACE_MONITOR_STATUS_GRACE)
    {
        return;
    }

    elapsed = (now->tv_sec - monitor->failed_at.tv_sec) * NANOSECONDS_PER_SECOND +
              (now->tv_nsec - monitor->failed_at.tv_nsec);
    if (elapsed < GRACE_NANOSECONDS)
    {
        return;
    }

    monitor->status = (int)POTR_TRACE_MONITOR_STATUS_STOPPED;
    result_out->action = (int)POTR_TRACE_MONITOR_ACTION_STOP;
    result_out->message_level = (int)CPLAT_TRACE_LEVEL_ERROR;
    (void)cplat_snprintf(result_out->message, sizeof(result_out->message),
                         "the trace config file did not recover within %d ms; recording is stopped",
                         POTR_TRACE_MONITOR_GRACE_MILLISECONDS);
}

/* 失敗した操作と OS の詳細を、理由の文にする。文が収まらない場合は、操作の名前だけを残す。 */
static void describe_error(char *reason, const char *operation, const cplat_error *detail)
{
    char text[160];

    text[0] = '\0';

    if (cplat_error_message(text, sizeof(text), detail) != CPLAT_OK)
    {
        text[0] = '\0';
    }

    /* 文字列の大きさの例外: capacity-constant - reason は引数のポインターで、配列の大きさを sizeof で求められない。 */
    if (cplat_snprintf(reason, REASON_SIZE, "%s failed: %.150s", operation, text) != CPLAT_OK)
    {
        /* 文字列の大きさの例外: capacity-constant - reason は引数のポインターで、配列の大きさを sizeof で求められない。 */
        (void)cplat_snprintf(reason, REASON_SIZE, "%s failed", operation);
    }
}
