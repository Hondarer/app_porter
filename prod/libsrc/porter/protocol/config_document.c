/**
 *******************************************************************************
 *  @file           config_document.c
 *  @brief          設定ファイルのバイナリ読み取りと JSONC 解析 (段階 1) を実装します。
 *******************************************************************************
 */

#include <stdint.h>
#include <string.h>

#include <cJSON.h>
#include <cJSON_JSONC.h>

#include <cplat/crt/file.h>
#include <cplat/crt/stdlib.h>
#include <cplat/runtime/memory_lock.h>

#include <porter/porter_result.h>
#include <porter/protocol/config_document.h>

/** 1 回の cplat_file_read() で読むチャンク サイズと初期読み取りバッファー容量 [byte]。 */
#define CONFIG_DOCUMENT_CHUNK_SIZE 4096U

/** 文字列内の "\u0000" 検出で使う字句解析状態。 */
typedef enum jsonc_scan_state
{
    JSONC_SCAN_NORMAL = 0,
    JSONC_SCAN_STRING = 1,
    JSONC_SCAN_LINE_COMMENT = 2,
    JSONC_SCAN_BLOCK_COMMENT = 3
} jsonc_scan_state;

static void offset_to_line_column(const char *buf, size_t len, size_t offset, uint32_t *line_out, uint32_t *col_out);
static int find_string_u0000_escape(const char *buf, size_t len, size_t *offset_out);
static int check_no_nul_or_u0000(const char *buf, size_t used, potr_internal_config_reporter *reporter);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_config_document_load(const char *config_path, potr_internal_config_reporter *reporter,
                                       struct cJSON **root_out)
{
    cplat_file file;
    char chunk[CONFIG_DOCUMENT_CHUNK_SIZE];
    char *buf = NULL;
    size_t cap = CONFIG_DOCUMENT_CHUNK_SIZE;
    size_t used = 0U;
    int ret = POTR_ERR_UNKNOWN;

    if (root_out != NULL)
    {
        *root_out = NULL;
    }

    if (config_path == NULL || root_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    /*
     * cplat_file_open() は、Windows でも削除の共有を許可して開くため、読んでいる間のほかのプロセスによる置き換えを妨げない。
     * 内容はバイト列のまま読み、鍵やパスフレーズの断片を残す中間のバッファーも使わない。
     */
    cplat_file_init(&file);

    if (cplat_file_open(&file, config_path, CPLAT_FILE_OPEN_READ, NULL) != CPLAT_OK)
    {
        return POTR_ERR_IO;
    }

    buf = (char *)cplat_malloc(cap);
    if (buf == NULL)
    {
        ret = POTR_ERR_OUT_OF_MEMORY;
        goto cleanup;
    }

    for (;;)
    {
        size_t n = 0U;

        if (cplat_file_read(&file, chunk, sizeof(chunk), &n, NULL) != CPLAT_OK)
        {
            ret = POTR_ERR_IO;
            goto cleanup;
        }

        /* 終端では 0 が返る。終端より前でも、指定した長さより短く読まれることがある。 */
        if (n == 0U)
        {
            break;
        }

        if (used > (SIZE_MAX - 1U) - n)
        {
            ret = POTR_ERR_OUT_OF_MEMORY;
            goto cleanup;
        }

        while (used + n + 1U > cap)
        {
            size_t next_cap;
            char *next_buf;

            if (cap > SIZE_MAX / 2U)
            {
                next_cap = used + n + 1U;
            }
            else
            {
                next_cap = cap * 2U;
            }

            /* 旧バッファーを解放前に容量全体へゼロ埋めするため、cplat_realloc() は使用しない。 */
            next_buf = (char *)cplat_malloc(next_cap);
            if (next_buf == NULL)
            {
                ret = POTR_ERR_OUT_OF_MEMORY;
                goto cleanup;
            }

            if (used > 0U)
            {
                memcpy(next_buf, buf, used);
            }

            cplat_secure_zero(buf, cap);
            cplat_free(buf);
            buf = next_buf;
            cap = next_cap;
        }

        memcpy(buf + used, chunk, n);
        used += n;
    }

    buf[used] = '\0';

    ret = potr_internal_config_document_parse(buf, used, reporter, root_out);

cleanup:
    /* 読み取り専用で開いたファイルであり、閉じる処理の失敗で結果を変えないため、戻り値は明示的に破棄する。 */
    (void)cplat_file_close(&file, NULL);
    cplat_secure_zero(chunk, sizeof(chunk));

    if (buf != NULL)
    {
        cplat_secure_zero(buf, cap);
        cplat_free(buf);
    }

    return ret;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_config_document_parse(const char *buf, size_t used, potr_internal_config_reporter *reporter,
                                        struct cJSON **root_out)
{
    cjson_app_jsonc_status jsonc_status = CJSON_APP_JSONC_SYNTAX_ERROR;
    size_t error_offset = 0U;
    cJSON *root = NULL;
    int ret;

    if (root_out != NULL)
    {
        *root_out = NULL;
    }

    if (buf == NULL || root_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    ret = check_no_nul_or_u0000(buf, used, reporter);
    if (ret != POTR_OK)
    {
        return ret;
    }

    /*
     * 構文の誤りの位置は、JSONC のラッパーが入力の先頭からの位置として error_offset に返す。
     * cJSON_GetErrorPtr() は、ラッパーが解放した正規化済みの複製を指すため使用しない。
     */
    root = cjson_app_cJSON_ParseJSONCWithLengthOpts(buf, used, &jsonc_status, &error_offset);

    if (jsonc_status == CJSON_APP_JSONC_OUT_OF_MEMORY)
    {
        if (root != NULL)
        {
            cjson_app_cJSON_Delete(root);
        }

        return POTR_ERR_OUT_OF_MEMORY;
    }

    if (jsonc_status == CJSON_APP_JSONC_SYNTAX_ERROR)
    {
        uint32_t line = 1U;
        uint32_t col = 1U;

        if (root != NULL)
        {
            cjson_app_cJSON_Delete(root);
        }

        offset_to_line_column(buf, used, error_offset, &line, &col);
        potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_SYNTAX, 0, 0, "", "JSONC syntax error", NULL,
                                          line, col);

        return POTR_ERR_INVALID_CONFIG;
    }

    if (jsonc_status != CJSON_APP_JSONC_OK || root == NULL)
    {
        if (root != NULL)
        {
            cjson_app_cJSON_Delete(root);
        }

        return (jsonc_status == CJSON_APP_JSONC_INVALID_ARGUMENT) ? POTR_ERR_UNKNOWN : POTR_ERR_OUT_OF_MEMORY;
    }

    *root_out = root;

    return POTR_OK;
}

/*
 * byte オフセット (0 始まり) を、1 始まりの行番号と byte 単位の列番号へ変換する。
 * 行区切りは '\n' とし、CRLF では '\r' も通常文字として列を 1 進める。
 */
static void offset_to_line_column(const char *buf, size_t len, size_t offset, uint32_t *line_out, uint32_t *col_out)
{
    size_t limit = (offset <= len) ? offset : len;
    uint32_t line = 1U;
    uint32_t col = 1U;
    size_t i;

    for (i = 0U; i < limit; i++)
    {
        if (buf[i] == '\n')
        {
            line++;
            col = 1U;
        }
        else
        {
            col++;
        }
    }

    *line_out = line;
    *col_out = col;
}

/*
 * コメントを除いた JSON 文字列中の "\u0000" エスケープを検出し、最初の '\' オフセットを返す。
 * "\\" は 2 byte 一組で消費するため、"\\u0000" のようにリテラルのバックスラッシュに続く "u0000" は許可する。
 */
static int find_string_u0000_escape(const char *buf, size_t len, size_t *offset_out)
{
    jsonc_scan_state state = JSONC_SCAN_NORMAL;
    size_t i = 0U;

    while (i < len)
    {
        char ch = buf[i];

        if (state == JSONC_SCAN_NORMAL)
        {
            if (ch == '"')
            {
                state = JSONC_SCAN_STRING;
            }
            else if (ch == '/' && (i + 1U) < len)
            {
                if (buf[i + 1U] == '/')
                {
                    state = JSONC_SCAN_LINE_COMMENT;
                    i += 2U;
                    continue;
                }

                if (buf[i + 1U] == '*')
                {
                    state = JSONC_SCAN_BLOCK_COMMENT;
                    i += 2U;
                    continue;
                }
            }

            i++;
        }
        else if (state == JSONC_SCAN_LINE_COMMENT)
        {
            if (ch == '\n')
            {
                state = JSONC_SCAN_NORMAL;
            }

            i++;
        }
        else if (state == JSONC_SCAN_BLOCK_COMMENT)
        {
            if (ch == '*' && (i + 1U) < len && buf[i + 1U] == '/')
            {
                state = JSONC_SCAN_NORMAL;
                i += 2U;
                continue;
            }

            i++;
        }
        else /* JSONC_SCAN_STRING */
        {
            if (ch == '\\')
            {
                if ((i + 5U) < len && buf[i + 1U] == 'u' && buf[i + 2U] == '0' && buf[i + 3U] == '0' &&
                    buf[i + 4U] == '0' && buf[i + 5U] == '0')
                {
                    *offset_out = i;
                    return 1;
                }

                if ((i + 1U) < len)
                {
                    i += 2U;
                }
                else
                {
                    i++;
                }
            }
            else
            {
                if (ch == '"')
                {
                    state = JSONC_SCAN_NORMAL;
                }

                i++;
            }
        }
    }

    return 0;
}

static int check_no_nul_or_u0000(const char *buf, size_t used, potr_internal_config_reporter *reporter)
{
    size_t i;
    size_t esc_offset = 0U;

    for (i = 0U; i < used; i++)
    {
        if (buf[i] == '\0')
        {
            uint32_t line = 1U;
            uint32_t col = 1U;
            offset_to_line_column(buf, used, i, &line, &col);
            potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_SYNTAX, 0, 0, "",
                                              "NUL byte is not allowed in config file", NULL, line, col);
            return POTR_ERR_INVALID_CONFIG;
        }
    }

    if (find_string_u0000_escape(buf, used, &esc_offset) != 0)
    {
        uint32_t line = 1U;
        uint32_t col = 1U;
        offset_to_line_column(buf, used, esc_offset, &line, &col);
        potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_SYNTAX, 0, 0, "",
                                          "U+0000 escape is not allowed in JSON strings", NULL, line, col);
        return POTR_ERR_INVALID_CONFIG;
    }

    return POTR_OK;
}
