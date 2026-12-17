/**
 *******************************************************************************
 *  @file           trace_file.c
 *  @brief          通信記録の記録ファイルの作成、書き込み、世代管理を実装します。
 *******************************************************************************
 */

#include <inttypes.h>
#include <string.h>
#include <time.h>

#include <cplat/crt/path.h>
#include <cplat/crt/stdio.h>
#include <cplat/crt/stdlib.h>
#include <cplat/crt/string.h>
#include <cplat/crt/time.h>
#include <cplat/runtime/process.h>

#include <porter/porter_result.h>
#include <porter/trace/trace_file.h>
#include <porter/trace/trace_format.h>

/** 同名のファイルがある場合に、連番を進めて作成を試みる回数の上限。 */
#define CREATE_ATTEMPT_MAX 10000U

/** ファイル名の、連番と拡張子の部分の長さの上限 [byte] (区切り、10 桁の連番、拡張子、NUL 終端)。 */
#define NAME_SUFFIX_SIZE ((size_t)24U)

/** ファイル名を組み立てる配列の大きさ [byte] (ステム、連番、拡張子、NUL 終端)。 */
#define FILE_NAME_SIZE (POTR_TRACE_FILE_STEM_SIZE + NAME_SUFFIX_SIZE)

/** 世代の配列を広げる単位 [件]。 */
#define GENERATION_GROW_COUNT ((size_t)16U)

/**
 *  @brief          作成後の世代が上限を満たすまで、古い世代から記録ファイルを削除します。
 *  @param[in,out]  file             管理情報。
 *  @param[in]      file_size_limit  ファイル 1 個の容量の上限 [byte]。
 *  @param[in]      generations      保存世代数 (これから作成する 1 個を含む)。
 *  @return         削除に失敗した件数。削除に失敗した世代も、管理の対象から外します。
 */
static size_t prune_generations(potr_internal_trace_file *file, uint64_t file_size_limit, uint32_t generations);

/**
 *  @brief          連番を進めながら、保存先に同名のファイルがない名前で記録ファイルを新規に作成します。
 *  @param[in,out]  file        管理情報。成功時は file->file が開いた状態になります。
 *  @param[in]      output_dir  保存先のディレクトリ。
 *  @param[out]     path_out    作成したファイルのパス。呼び出し元が cplat_free() で解放します。
 *  @param[out]     detail_out  失敗の詳細。NULL 不可。
 *  @return         POTR_OK、POTR_ERR_IO、または POTR_ERR_OUT_OF_MEMORY。
 */
static int create_new_file(potr_internal_trace_file *file, const char *output_dir, char **path_out,
                           cplat_error *detail_out);

/**
 *  @brief          作成した記録ファイルを世代の配列の末尾へ加えます。
 *  @param[in,out]  file  管理情報。
 *  @param[in]      path  記録ファイルのパス。成功時は所有を配列へ移します。
 *  @return         POTR_OK、または POTR_ERR_OUT_OF_MEMORY。
 */
static int append_generation(potr_internal_trace_file *file, char *path);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_file_init(potr_internal_trace_file *file, int64_t service_id, const cplat_utc_time *opened_at)
{
    struct tm utc_tm;
    time_t seconds;

    if (file == NULL || opened_at == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    memset(file, 0, sizeof(*file));
    cplat_file_init(&file->file);
    file->next_sequence = 1U;

    seconds = (time_t)opened_at->tv_sec;
    memset(&utc_tm, 0, sizeof(utc_tm));

    if (cplat_gmtime(&utc_tm, &seconds) != CPLAT_OK)
    {
        return POTR_ERR_UNKNOWN;
    }

    if (cplat_snprintf(file->stem, sizeof(file->stem), "porter-trace-%" PRId64 "-%04d%02d%02dT%02d%02d%02dZ-%" PRIu32,
                       service_id, utc_tm.tm_year + 1900, utc_tm.tm_mon + 1, utc_tm.tm_mday, utc_tm.tm_hour,
                       utc_tm.tm_min, utc_tm.tm_sec, cplat_process_get_pid()) != CPLAT_OK)
    {
        return POTR_ERR_UNKNOWN;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_file_dispose(potr_internal_trace_file *file)
{
    size_t i;

    if (file == NULL)
    {
        return;
    }

    /* 破棄の経路では、閉じる処理の失敗を伝える先がないため、戻り値は使わない。 */
    (void)potr_internal_trace_file_close(file, NULL);

    for (i = 0U; i < file->generation_count; i++)
    {
        cplat_free(file->generations[i].path);
    }

    if (file->generations != NULL)
    {
        cplat_free(file->generations);
        file->generations = NULL;
    }

    file->generation_count = 0U;
    file->generation_capacity = 0U;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_file_open_next(potr_internal_trace_file *file, const char *output_dir, uint64_t file_size_limit,
                                       uint32_t generations, size_t *remove_failures_out, cplat_error *detail_out)
{
    uint8_t header[POTR_TRACE_FORMAT_FILE_HEADER_SIZE];
    cplat_error detail;
    char *path = NULL;
    size_t remove_failures;
    int ret;

    cplat_error_clear(&detail);

    if (remove_failures_out != NULL)
    {
        *remove_failures_out = 0U;
    }

    ret = potr_internal_trace_file_close(file, &detail);

    if (ret == POTR_OK)
    {
        /* 空きがない保存先でも次の世代を作れるよう、作成の前に古い世代を削除する。 */
        remove_failures = prune_generations(file, file_size_limit, generations);

        if (remove_failures_out != NULL)
        {
            *remove_failures_out = remove_failures;
        }

        ret = create_new_file(file, output_dir, &path, &detail);
    }

    if (ret == POTR_OK)
    {
        file->is_open = 1;
        file->written = 0U;
        ret = append_generation(file, path);
        if (ret != POTR_OK)
        {
            /* 管理の対象にできなかったファイルは、世代の切り替えで削除できなくなるため、ここで削除する。 */
            (void)cplat_file_close(&file->file, NULL);
            file->is_open = 0;
            (void)cplat_remove(path, NULL);
            cplat_free(path);
        }
    }

    if (ret == POTR_OK)
    {
        potr_internal_trace_format_write_file_header(header);
        ret = potr_internal_trace_file_write(file, header, sizeof(header), &detail);
        if (ret != POTR_OK)
        {
            /* 先頭のブロックがないファイルは解析できないため、閉じる。世代としては残し、切り替えで削除する。 */
            (void)potr_internal_trace_file_close(file, NULL);
        }
    }

    if (detail_out != NULL)
    {
        *detail_out = detail;
    }

    return ret;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_file_needs_rotation(const potr_internal_trace_file *file, size_t next_size,
                                            uint64_t file_size_limit)
{
    if (file->is_open == 0 || file->written <= (uint64_t)POTR_TRACE_FORMAT_FILE_HEADER_SIZE)
    {
        return 0;
    }

    return (file->written + (uint64_t)next_size > file_size_limit) ? 1 : 0;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_file_write(potr_internal_trace_file *file, const void *data, size_t size,
                                   cplat_error *detail_out)
{
    if (file->is_open == 0)
    {
        cplat_error_clear(detail_out);
        return POTR_ERR_IO;
    }

    if (cplat_file_write(&file->file, data, size, detail_out) != CPLAT_OK)
    {
        return POTR_ERR_IO;
    }

    file->written += (uint64_t)size;
    file->generations[file->generation_count - 1U].size = file->written;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_file_close(potr_internal_trace_file *file, cplat_error *detail_out)
{
    cplat_error_clear(detail_out);

    if (file->is_open == 0)
    {
        return POTR_OK;
    }

    file->is_open = 0;

    if (cplat_file_close(&file->file, detail_out) != CPLAT_OK)
    {
        return POTR_ERR_IO;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

static size_t prune_generations(potr_internal_trace_file *file, uint64_t file_size_limit, uint32_t generations)
{
    size_t failures = 0U;
    size_t keep_max = (generations > 0U) ? (size_t)generations - 1U : 0U;
    uint64_t budget = file_size_limit * (uint64_t)keep_max;
    uint64_t total = 0U;
    size_t remove_count = 0U;
    size_t i;

    for (i = 0U; i < file->generation_count; i++)
    {
        total += file->generations[i].size;
    }

    /* 古い順に、件数と合計の長さの両方が上限に収まるまで、削除する件数を増やす。 */
    while (remove_count < file->generation_count &&
           (file->generation_count - remove_count > keep_max || total > budget))
    {
        total -= file->generations[remove_count].size;
        remove_count++;
    }

    for (i = 0U; i < remove_count; i++)
    {
        cplat_error detail;

        cplat_error_clear(&detail);

        /* 利用者が先に削除したファイルは、削除できた場合と同じに扱う。 */
        if (cplat_remove(file->generations[i].path, &detail) != CPLAT_OK &&
            cplat_error_is(&detail, CPLAT_CAUSE_NOT_FOUND) == 0)
        {
            failures++;
        }

        cplat_free(file->generations[i].path);
    }

    if (remove_count > 0U)
    {
        memmove(file->generations, file->generations + remove_count,
                (file->generation_count - remove_count) * sizeof(file->generations[0]));
        file->generation_count -= remove_count;
    }

    return failures;
}

/* Doxygen コメントは、宣言に記載 */

static int create_new_file(potr_internal_trace_file *file, const char *output_dir, char **path_out,
                           cplat_error *detail_out)
{
    size_t path_size = strlen(output_dir) + sizeof(file->stem) + NAME_SUFFIX_SIZE + 1U;
    char name[FILE_NAME_SIZE];
    char *path;
    unsigned int attempt;

    *path_out = NULL;

    path = (char *)cplat_malloc(path_size);
    if (path == NULL)
    {
        cplat_error_clear(detail_out);
        return POTR_ERR_OUT_OF_MEMORY;
    }

    for (attempt = 0U; attempt < CREATE_ATTEMPT_MAX; attempt++)
    {
        int open_ret;

        if (cplat_snprintf(name, sizeof(name), "%s-%04" PRIu32 ".pcapng", file->stem, file->next_sequence) !=
                CPLAT_OK ||
            cplat_path_join(path, path_size, detail_out, output_dir, name) != CPLAT_OK)
        {
            break;
        }

        file->next_sequence++;

        open_ret = cplat_file_open(&file->file, path,
                                   CPLAT_FILE_OPEN_CREATE | CPLAT_FILE_OPEN_CREATE_NEW | CPLAT_FILE_OPEN_OWNER_ONLY |
                                       CPLAT_FILE_OPEN_WRITE,
                                   detail_out);
        if (open_ret == CPLAT_OK)
        {
            *path_out = path;
            return POTR_OK;
        }

        /* 同名のファイルは、ほかの起動やほかのプロセスが作成したものである。上書きせず、別名を試す。 */
        if (cplat_error_is(detail_out, CPLAT_CAUSE_ALREADY_EXISTS) == 0)
        {
            break;
        }
    }

    cplat_free(path);

    return POTR_ERR_IO;
}

/* Doxygen コメントは、宣言に記載 */

static int append_generation(potr_internal_trace_file *file, char *path)
{
    if (file->generation_count == file->generation_capacity)
    {
        size_t new_capacity = file->generation_capacity + GENERATION_GROW_COUNT;
        potr_internal_trace_file_generation *grown = (potr_internal_trace_file_generation *)cplat_realloc(
            file->generations, new_capacity, sizeof(file->generations[0]));

        if (grown == NULL)
        {
            return POTR_ERR_OUT_OF_MEMORY;
        }

        file->generations = grown;
        file->generation_capacity = new_capacity;
    }

    file->generations[file->generation_count].path = path;
    file->generations[file->generation_count].size = 0U;
    file->generation_count++;

    return POTR_OK;
}
