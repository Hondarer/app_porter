/**
 *******************************************************************************
 *  @file           config_trace.c
 *  @brief          トレース設定ファイルのパス導出・検証を実装します。
 *******************************************************************************
 */

#include <ctype.h>
#include <inttypes.h>
#include <string.h>

#include <cJSON.h>
#include <cJSON_PatchCheck.h>
#include <cJSON_Integer.h>

#include <cplat/crt/path.h>
#include <cplat/crt/stdio.h>
#include <cplat/crt/stdlib.h>

#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/protocol/config_document.h>
#include <porter/protocol/config_report.h>
#include <porter/protocol/config_trace.h>

/** ファイル 1 個の容量上限の既定値 (64 MiB)。 */
#define TRACE_DEFAULT_FILE_SIZE_LIMIT ((uint64_t)67108864U)

/** 保存世代数の既定値。 */
#define TRACE_DEFAULT_GENERATIONS ((uint32_t)10U)

/** 未出力記録のメモリ上限の既定値 (16 MiB)。 */
#define TRACE_DEFAULT_BUFFER_LIMIT ((uint64_t)16777216U)

/** 保存先の空き容量の下限の既定値 (1 GiB)。 */
#define TRACE_DEFAULT_MIN_FREE_SPACE ((uint64_t)1073741824U)

/** head_bytes の最大値 (max_payload の最大値)。 */
#define TRACE_HEAD_BYTES_MAX ((uint32_t)POTR_MAX_PAYLOAD)

/** file_size_limit と buffer_limit の最小値 (1 MiB)。 */
#define TRACE_SIZE_LIMIT_MIN ((uint64_t)1048576U)

/** generations の最小値。書き込み中と直前の 1 世代を残します。 */
#define TRACE_GENERATIONS_MIN ((uint32_t)2U)

/** generations の最大値。 */
#define TRACE_GENERATIONS_MAX ((uint32_t)1000U)

/**
 *  @brief          文字列が指定サフィックスで終わるか大文字小文字を区別せずに判定します。
 */
static int ends_with_case_insensitive(const char *str, size_t str_len, const char *suffix, size_t suffix_len);

/**
 *  @brief          トレース設定のルート構造を検証します。
 */
static int validate_trace_root(const cJSON *root, potr_internal_config_reporter *reporter, int *has_error);

/**
 *  @brief          トレース設定の 1 サービス分を検証します。
 */
static int validate_trace_service(const cJSON *svc_obj, int64_t service_id, const char *service_path,
                                  potr_internal_config_reporter *reporter, int *has_error);

/**
 *  @brief          検査済みの 1 サービス分の項目から、記録設定の値を取り出します。
 */
static void decode_trace_service(const cJSON *svc_obj, potr_trace_service_config *config_out);

/**
 *  @brief          必須の項目がないことを報告します。
 */
static int report_missing(potr_internal_config_reporter *reporter, int64_t service_id, const char *service_path,
                          const char *key, const char *expected);

/**
 *  @brief          verbosity 文字列を解析します。
 */
static int parse_verbosity(const cJSON *item, potr_trace_verbosity *out, const char **err_msg);

/**
 *  @brief          allow_body_types 配列を解析します。
 */
static int parse_body_types(const cJSON *item, uint32_t *out, const char **err_msg);

/**
 *  @brief          uint32 を指定範囲で解析します。
 */
static int parse_uint32_in_range(const cJSON *item, uint32_t min_val, uint32_t max_val, uint32_t *out,
                                 const char **err_msg);

/**
 *  @brief          uint64 を下限つきで解析します。
 */
static int parse_uint64_at_least(const cJSON *item, uint64_t min_val, uint64_t *out, const char **err_msg);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_config_derive_path(const char *config_path, char **trace_path_out)
{
    size_t config_len;
    size_t base_len;
    size_t trace_len;
    char *trace_path;

    if (config_path == NULL || trace_path_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    *trace_path_out = NULL;
    config_len = strlen(config_path);

    /* 末尾から .json または .jsonc を大文字小文字を区別せず除去。 */
    if (ends_with_case_insensitive(config_path, config_len, ".jsonc", 6U))
    {
        base_len = config_len - 6U;
    }
    else if (ends_with_case_insensitive(config_path, config_len, ".json", 5U))
    {
        base_len = config_len - 5U;
    }
    else
    {
        base_len = config_len;
    }

    /* .trace.jsonc を付加 (12 文字 + NUL)。 */
    trace_len = base_len + sizeof(POTR_TRACE_CONFIG_EXTENSION); /* sizeof はヌル文字を含む */

    /* 終端のヌル文字を含めて PLATFORM_LONG_PATH_UTF8_SIZE に収まらない長さは、OS が扱えないため失敗とする。 */
    if (trace_len > (size_t)PLATFORM_LONG_PATH_UTF8_SIZE)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    trace_path = (char *)cplat_malloc(trace_len);
    if (trace_path == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    memcpy(trace_path, config_path, base_len);
    memcpy(trace_path + base_len, POTR_TRACE_CONFIG_EXTENSION, sizeof(POTR_TRACE_CONFIG_EXTENSION));

    *trace_path_out = trace_path;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_config_validate(const char *trace_path, potr_internal_config_reporter *reporter)
{
    cJSON *root = NULL;
    int ret;
    int has_error = 0;

    if (trace_path == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    ret = potr_internal_config_document_load(trace_path, reporter, &root);
    if (ret != POTR_OK)
    {
        return ret;
    }

    ret = validate_trace_root(root, reporter, &has_error);
    cjson_app_cJSON_Delete(root);

    if (ret == POTR_ERR_OUT_OF_MEMORY)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    return (has_error != 0) ? POTR_ERR_INVALID_CONFIG : POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_config_decode_service(const struct cJSON *root, int64_t service_id,
                                              potr_internal_config_reporter *reporter,
                                              potr_trace_service_config *config_out, int *found_out)
{
    char id_key[32];
    const cJSON *child;
    const cJSON *svc_obj = NULL;
    potr_internal_config_path_buf svc_path;
    int has_error = 0;
    int ret;

    if (root == NULL || config_out == NULL || found_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    potr_internal_trace_config_init_defaults(config_out);
    *found_out = 0;

    if (!cjson_app_cJSON_IsObject(root))
    {
        potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_TYPE_MISMATCH, 0, 0, "",
                                          "root value must be a JSON object", "object", 0U, 0U);
        return POTR_ERR_INVALID_CONFIG;
    }

    /* int64_t の 10 進表記は符号を含めて 20 文字以内のため、切り詰めは起きない。 */
    if (cplat_snprintf(id_key, sizeof(id_key), "%" PRId64, service_id) != CPLAT_OK)
    {
        return POTR_ERR_UNKNOWN;
    }

    ret = potr_internal_config_path_push(&svc_path, "", id_key);
    if (ret != POTR_OK)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    for (child = root->child; child != NULL; child = child->next)
    {
        if (child->string == NULL || strcmp(child->string, id_key) != 0)
        {
            continue;
        }

        if (svc_obj != NULL)
        {
            potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_DUPLICATE_KEY, 1, service_id, svc_path.ptr,
                                              "duplicate key", NULL, 0U, 0U);
            potr_internal_config_path_dispose(&svc_path);

            return POTR_ERR_INVALID_CONFIG;
        }

        svc_obj = child;
    }

    if (svc_obj == NULL)
    {
        potr_internal_config_path_dispose(&svc_path);

        return POTR_OK;
    }

    ret = validate_trace_service(svc_obj, service_id, svc_path.ptr, reporter, &has_error);
    potr_internal_config_path_dispose(&svc_path);

    if (ret == POTR_ERR_OUT_OF_MEMORY)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    if (has_error != 0)
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    decode_trace_service(svc_obj, config_out);
    *found_out = 1;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_config_init_defaults(potr_trace_service_config *config)
{
    if (config == NULL)
    {
        return;
    }

    memset(config, 0, sizeof(*config));
    config->enabled = 1;
    config->verbosity = POTR_TRACE_VERBOSITY_METADATA;
    config->head_size = 0U;
    config->allow_body_types = 0U;
    config->plaintext = 0;
    config->pad1 = 0U;
    config->output_dir = NULL;
    config->file_size_limit = TRACE_DEFAULT_FILE_SIZE_LIMIT;
    config->generations = TRACE_DEFAULT_GENERATIONS;
    config->pad2 = 0U;
    config->buffer_limit = TRACE_DEFAULT_BUFFER_LIMIT;
    config->min_free_space = TRACE_DEFAULT_MIN_FREE_SPACE;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_config_owned_dispose(potr_internal_trace_config_owned *owned)
{
    if (owned == NULL)
    {
        return;
    }

    if (owned->configs != NULL)
    {
        cplat_free(owned->configs);
        owned->configs = NULL;
    }

    if (owned->service_ids != NULL)
    {
        cplat_free(owned->service_ids);
        owned->service_ids = NULL;
    }

    if (owned->document != NULL)
    {
        cjson_app_cJSON_Delete(owned->document);
        owned->document = NULL;
    }

    owned->count = 0U;
}

/* Doxygen コメントは、宣言に記載 */

static int ends_with_case_insensitive(const char *str, size_t str_len, const char *suffix, size_t suffix_len)
{
    size_t i;

    if (str_len < suffix_len)
    {
        return 0;
    }

    for (i = 0U; i < suffix_len; i++)
    {
        char c1 = str[str_len - suffix_len + i];
        char c2 = suffix[i];

        if (tolower((unsigned char)c1) != tolower((unsigned char)c2))
        {
            return 0;
        }
    }

    return 1;
}

/* Doxygen コメントは、宣言に記載 */

static int validate_trace_root(const cJSON *root, potr_internal_config_reporter *reporter, int *has_error)
{
    const cJSON *child;

    if (!cjson_app_cJSON_IsObject(root))
    {
        *has_error = 1;
        potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_TYPE_MISMATCH, 0, 0, "",
                                          "root value must be a JSON object", "object", 0U, 0U);
        return POTR_ERR_INVALID_CONFIG;
    }

    /* ルート オブジェクトのキーはサービス ID (十進文字列)。 */
    for (child = root->child; child != NULL; child = child->next)
    {
        const char *id_key = (child->string != NULL) ? child->string : "";
        int64_t service_id = 0;
        potr_internal_config_path_buf svc_path;
        int ret;

        /* JSON Pointer パスを先に構築。 */
        ret = potr_internal_config_path_push(&svc_path, "", id_key);
        if (ret != POTR_OK)
        {
            return POTR_ERR_OUT_OF_MEMORY;
        }

        /* 重複キーの検査。 */
        {
            const cJSON *prev;
            int is_dup = 0;

            for (prev = root->child; prev != NULL && prev != child; prev = prev->next)
            {
                if (prev->string != NULL && strcmp(prev->string, id_key) == 0)
                {
                    is_dup = 1;
                    break;
                }
            }

            if (is_dup != 0)
            {
                *has_error = 1;
                potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_DUPLICATE_KEY, 0, 0, svc_path.ptr,
                                                  "duplicate key", NULL, 0U, 0U);
                potr_internal_config_path_dispose(&svc_path);
                continue;
            }
        }

        /* サービス ID の正規性を検査。 */
        if (cplat_parse_int64(&service_id, id_key, 10) != CPLAT_OK)
        {
            *has_error = 1;
            potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_INVALID_SERVICE_ID, 0, 0, svc_path.ptr,
                                              "service id must be a canonical decimal int64",
                                              "canonical decimal int64 (-9223372036854775808..9223372036854775807)", 0U,
                                              0U);
            potr_internal_config_path_dispose(&svc_path);
            continue;
        }

        /* 先頭 0 付きの表記を拒否 (例: "010")。 */
        if (id_key[0] == '0' && id_key[1] != '\0')
        {
            *has_error = 1;
            potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_INVALID_SERVICE_ID, 0, 0, svc_path.ptr,
                                              "service id must not have leading zeros",
                                              "canonical decimal int64 (-9223372036854775808..9223372036854775807)", 0U,
                                              0U);
            potr_internal_config_path_dispose(&svc_path);
            continue;
        }

        /* "-0" を拒否。 */
        if (strcmp(id_key, "-0") == 0)
        {
            *has_error = 1;
            potr_internal_config_report_issue(
                reporter, POTR_CONFIG_ISSUE_INVALID_SERVICE_ID, 0, 0, svc_path.ptr, "negative zero is not allowed",
                "canonical decimal int64 (-9223372036854775808..9223372036854775807)", 0U, 0U);
            potr_internal_config_path_dispose(&svc_path);
            continue;
        }

        /* サービスオブジェクトの検証。 */
        ret = validate_trace_service(child, service_id, svc_path.ptr, reporter, has_error);
        potr_internal_config_path_dispose(&svc_path);

        if (ret == POTR_ERR_OUT_OF_MEMORY)
        {
            return POTR_ERR_OUT_OF_MEMORY;
        }
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

static int validate_trace_service(const cJSON *svc_obj, int64_t service_id, const char *service_path,
                                  potr_internal_config_reporter *reporter, int *has_error)
{
    const cJSON *child;
    int enabled = 1;
    int is_head_n = 0;
    int has_head_bytes = 0;
    int has_output_dir = 0;

    if (!cjson_app_cJSON_IsObject(svc_obj))
    {
        *has_error = 1;
        potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_TYPE_MISMATCH, 1, service_id, service_path,
                                          "service entry must be a JSON object", "object", 0U, 0U);
        return POTR_OK;
    }

    for (child = svc_obj->child; child != NULL; child = child->next)
    {
        const char *key = (child->string != NULL) ? child->string : "";
        potr_internal_config_path_buf key_path;
        int ret;

        /* 重複キーの検査。 */
        {
            const cJSON *prev;
            int is_dup = 0;

            for (prev = svc_obj->child; prev != NULL && prev != child; prev = prev->next)
            {
                if (prev->string != NULL && strcmp(prev->string, key) == 0)
                {
                    is_dup = 1;
                    break;
                }
            }

            if (is_dup != 0)
            {
                *has_error = 1;
                ret = potr_internal_config_path_push(&key_path, service_path, key);
                if (ret != POTR_OK)
                {
                    return POTR_ERR_OUT_OF_MEMORY;
                }

                potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_DUPLICATE_KEY, 1, service_id,
                                                  key_path.ptr, "duplicate key", NULL, 0U, 0U);
                potr_internal_config_path_dispose(&key_path);
                continue;
            }
        }

        ret = potr_internal_config_path_push(&key_path, service_path, key);
        if (ret != POTR_OK)
        {
            return POTR_ERR_OUT_OF_MEMORY;
        }

        /* 各項目の検証。 */
        if (strcmp(key, "enabled") == 0)
        {
            if (!cjson_app_cJSON_IsBool(child))
            {
                *has_error = 1;
                potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_TYPE_MISMATCH, 1, service_id,
                                                  key_path.ptr, "expected boolean", "true or false", 0U, 0U);
            }
            else if (cjson_app_cJSON_IsFalse(child))
            {
                enabled = 0;
            }
        }
        else if (strcmp(key, "verbosity") == 0)
        {
            potr_trace_verbosity v;
            const char *err_msg = NULL;

            if (parse_verbosity(child, &v, &err_msg) == 0)
            {
                *has_error = 1;
                potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_INVALID_VALUE, 1, service_id,
                                                  key_path.ptr, err_msg, "metadata|head_n|full", 0U, 0U);
            }
            else if (v == POTR_TRACE_VERBOSITY_HEAD_N)
            {
                is_head_n = 1;
            }
        }
        else if (strcmp(key, "head_bytes") == 0)
        {
            uint32_t v;
            const char *err_msg = NULL;

            has_head_bytes = 1;

            if (parse_uint32_in_range(child, 1U, TRACE_HEAD_BYTES_MAX, &v, &err_msg) == 0)
            {
                *has_error = 1;
                potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_OUT_OF_RANGE, 1, service_id, key_path.ptr,
                                                  err_msg, "1..65411", 0U, 0U);
            }
        }
        else if (strcmp(key, "allow_body_types") == 0)
        {
            uint32_t v;
            const char *err_msg = NULL;

            if (parse_body_types(child, &v, &err_msg) == 0)
            {
                *has_error = 1;
                potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_INVALID_VALUE, 1, service_id,
                                                  key_path.ptr, err_msg, "array of PING|REPORT|FLOW_CONTROL|HANDSHAKE",
                                                  0U, 0U);
            }
        }
        else if (strcmp(key, "plaintext") == 0)
        {
            if (!cjson_app_cJSON_IsBool(child))
            {
                *has_error = 1;
                potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_TYPE_MISMATCH, 1, service_id,
                                                  key_path.ptr, "expected boolean", "true or false", 0U, 0U);
            }
        }
        else if (strcmp(key, "output_dir") == 0)
        {
            has_output_dir = 1;

            if (!cjson_app_cJSON_IsString(child) || child->valuestring == NULL)
            {
                *has_error = 1;
                potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_TYPE_MISMATCH, 1, service_id,
                                                  key_path.ptr, "expected string", "absolute path", 0U, 0U);
            }
            else if (cplat_path_is_absolute(child->valuestring) == 0)
            {
                /* 相対パスは実行時の作業ディレクトリに依存するため、空文字列を含めて拒否します。 */
                *has_error = 1;
                potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_INVALID_VALUE, 1, service_id,
                                                  key_path.ptr, "path must be absolute", "absolute path", 0U, 0U);
            }
        }
        else if (strcmp(key, "file_size_limit") == 0)
        {
            uint64_t v;
            const char *err_msg = NULL;

            if (parse_uint64_at_least(child, TRACE_SIZE_LIMIT_MIN, &v, &err_msg) == 0)
            {
                *has_error = 1;
                potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_OUT_OF_RANGE, 1, service_id, key_path.ptr,
                                                  err_msg, "1048576 or more", 0U, 0U);
            }
        }
        else if (strcmp(key, "generations") == 0)
        {
            uint32_t v;
            const char *err_msg = NULL;

            if (parse_uint32_in_range(child, TRACE_GENERATIONS_MIN, TRACE_GENERATIONS_MAX, &v, &err_msg) == 0)
            {
                *has_error = 1;
                potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_OUT_OF_RANGE, 1, service_id, key_path.ptr,
                                                  err_msg, "2..1000", 0U, 0U);
            }
        }
        else if (strcmp(key, "buffer_limit") == 0)
        {
            uint64_t v;
            const char *err_msg = NULL;

            if (parse_uint64_at_least(child, TRACE_SIZE_LIMIT_MIN, &v, &err_msg) == 0)
            {
                *has_error = 1;
                potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_OUT_OF_RANGE, 1, service_id, key_path.ptr,
                                                  err_msg, "1048576 or more", 0U, 0U);
            }
        }
        else if (strcmp(key, "min_free_space") == 0)
        {
            uint64_t v;
            const char *err_msg = NULL;

            if (parse_uint64_at_least(child, 0U, &v, &err_msg) == 0)
            {
                *has_error = 1;
                potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_OUT_OF_RANGE, 1, service_id, key_path.ptr,
                                                  err_msg, "0..18446744073709551615", 0U, 0U);
            }
        }
        else
        {
            *has_error = 1;
            potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_UNKNOWN_KEY, 1, service_id, key_path.ptr,
                                              "unknown key", NULL, 0U, 0U);
        }

        potr_internal_config_path_dispose(&key_path);
    }

    /* verbosity が head_n の場合は、head_bytes を省略できません。 */
    if (is_head_n != 0 && has_head_bytes == 0)
    {
        *has_error = 1;

        if (report_missing(reporter, service_id, service_path, "head_bytes", "1..65411") != POTR_OK)
        {
            return POTR_ERR_OUT_OF_MEMORY;
        }
    }

    /* 記録を有効にする場合は、output_dir を省略できません (enabled の省略は有効)。 */
    if (enabled != 0 && has_output_dir == 0)
    {
        *has_error = 1;

        if (report_missing(reporter, service_id, service_path, "output_dir", "absolute path") != POTR_OK)
        {
            return POTR_ERR_OUT_OF_MEMORY;
        }
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

static void decode_trace_service(const cJSON *svc_obj, potr_trace_service_config *config_out)
{
    const cJSON *child;
    const char *err_msg = NULL;

    /* validate_trace_service() が成功した項目だけを渡すため、各解析の失敗は起きない。戻り値は使わない。 */
    for (child = svc_obj->child; child != NULL; child = child->next)
    {
        const char *key = (child->string != NULL) ? child->string : "";

        if (strcmp(key, "enabled") == 0)
        {
            config_out->enabled = cjson_app_cJSON_IsFalse(child) ? 0 : 1;
        }
        else if (strcmp(key, "verbosity") == 0)
        {
            (void)parse_verbosity(child, &config_out->verbosity, &err_msg);
        }
        else if (strcmp(key, "head_bytes") == 0)
        {
            (void)parse_uint32_in_range(child, 1U, TRACE_HEAD_BYTES_MAX, &config_out->head_size, &err_msg);
        }
        else if (strcmp(key, "allow_body_types") == 0)
        {
            (void)parse_body_types(child, &config_out->allow_body_types, &err_msg);
        }
        else if (strcmp(key, "plaintext") == 0)
        {
            config_out->plaintext = cjson_app_cJSON_IsTrue(child) ? 1 : 0;
        }
        else if (strcmp(key, "output_dir") == 0)
        {
            config_out->output_dir = child->valuestring;
        }
        else if (strcmp(key, "file_size_limit") == 0)
        {
            (void)parse_uint64_at_least(child, TRACE_SIZE_LIMIT_MIN, &config_out->file_size_limit, &err_msg);
        }
        else if (strcmp(key, "generations") == 0)
        {
            (void)parse_uint32_in_range(child, TRACE_GENERATIONS_MIN, TRACE_GENERATIONS_MAX, &config_out->generations,
                                        &err_msg);
        }
        else if (strcmp(key, "buffer_limit") == 0)
        {
            (void)parse_uint64_at_least(child, TRACE_SIZE_LIMIT_MIN, &config_out->buffer_limit, &err_msg);
        }
        else
        {
            /* 残るキーは min_free_space だけである (知らないキーは検査で誤りになる)。 */
            (void)parse_uint64_at_least(child, 0U, &config_out->min_free_space, &err_msg);
        }
    }
}

/* Doxygen コメントは、宣言に記載 */

static int report_missing(potr_internal_config_reporter *reporter, int64_t service_id, const char *service_path,
                          const char *key, const char *expected)
{
    potr_internal_config_path_buf key_path;
    int ret;

    ret = potr_internal_config_path_push(&key_path, service_path, key);
    if (ret != POTR_OK)
    {
        return ret;
    }

    potr_internal_config_report_issue(reporter, POTR_CONFIG_ISSUE_MISSING, 1, service_id, key_path.ptr,
                                      "required key is missing", expected, 0U, 0U);
    potr_internal_config_path_dispose(&key_path);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

static int parse_verbosity(const cJSON *item, potr_trace_verbosity *out, const char **err_msg)
{
    if (!cjson_app_cJSON_IsString(item) || item->valuestring == NULL)
    {
        *err_msg = "expected string";
        return 0;
    }

    if (strcmp(item->valuestring, "metadata") == 0)
    {
        *out = POTR_TRACE_VERBOSITY_METADATA;
        return 1;
    }

    if (strcmp(item->valuestring, "head_n") == 0)
    {
        *out = POTR_TRACE_VERBOSITY_HEAD_N;
        return 1;
    }

    if (strcmp(item->valuestring, "full") == 0)
    {
        *out = POTR_TRACE_VERBOSITY_FULL;
        return 1;
    }

    *err_msg = "unknown verbosity";

    return 0;
}

/* Doxygen コメントは、宣言に記載 */

static int parse_body_types(const cJSON *item, uint32_t *out, const char **err_msg)
{
    const cJSON *elem;
    uint32_t mask = 0U;

    if (!cjson_app_cJSON_IsArray(item))
    {
        *err_msg = "expected array";
        return 0;
    }

    for (elem = item->child; elem != NULL; elem = elem->next)
    {
        uint32_t bit;

        if (!cjson_app_cJSON_IsString(elem) || elem->valuestring == NULL)
        {
            *err_msg = "array element must be a string";
            return 0;
        }

        if (strcmp(elem->valuestring, "PING") == 0)
        {
            bit = (uint32_t)POTR_TRACE_BODY_PING;
        }
        else if (strcmp(elem->valuestring, "REPORT") == 0)
        {
            bit = (uint32_t)POTR_TRACE_BODY_REPORT;
        }
        else if (strcmp(elem->valuestring, "FLOW_CONTROL") == 0)
        {
            bit = (uint32_t)POTR_TRACE_BODY_FLOW_CONTROL;
        }
        else if (strcmp(elem->valuestring, "HANDSHAKE") == 0)
        {
            bit = (uint32_t)POTR_TRACE_BODY_HANDSHAKE;
        }
        else
        {
            *err_msg = "unknown body type";
            return 0;
        }

        if ((mask & bit) != 0U)
        {
            *err_msg = "duplicate body type";
            return 0;
        }

        mask |= bit;
    }

    *out = mask;

    return 1;
}

/* Doxygen コメントは、宣言に記載 */

static int parse_uint32_in_range(const cJSON *item, uint32_t min_val, uint32_t max_val, uint32_t *out,
                                 const char **err_msg)
{
    int64_t i64 = 0;

    if (!cjson_app_cJSON_IsNumber(item))
    {
        *err_msg = "expected integer";
        return 0;
    }

    if (!cjson_app_cJSON_GetInt64Value(item, &i64))
    {
        *err_msg = "value is out of range";
        return 0;
    }

    if (i64 < (int64_t)min_val || i64 > (int64_t)max_val)
    {
        *err_msg = "value is out of range";
        return 0;
    }

    *out = (uint32_t)i64;

    return 1;
}

/* Doxygen コメントは、宣言に記載 */

static int parse_uint64_at_least(const cJSON *item, uint64_t min_val, uint64_t *out, const char **err_msg)
{
    int64_t i64 = 0;
    uint64_t u64 = 0U;

    if (!cjson_app_cJSON_IsNumber(item))
    {
        *err_msg = "expected integer";
        return 0;
    }

    if (cjson_app_cJSON_GetInt64Value(item, &i64))
    {
        if (i64 < 0 || (uint64_t)i64 < min_val)
        {
            *err_msg = "value is out of range";
            return 0;
        }

        *out = (uint64_t)i64;
        return 1;
    }

    if (cjson_app_cJSON_GetUInt64Value(item, &u64))
    {
        if (u64 < min_val)
        {
            *err_msg = "value is out of range";
            return 0;
        }

        *out = u64;
        return 1;
    }

    *err_msg = "value is out of range";

    return 0;
}
