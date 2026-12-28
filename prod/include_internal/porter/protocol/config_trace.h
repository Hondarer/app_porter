/**
 *******************************************************************************
 *  @file           config_trace.h
 *  @brief          トレース設定ファイルのパス導出・検証を提供します。
 *******************************************************************************
 */

#ifndef POTR_PROTOCOL_CONFIG_TRACE_H
#define POTR_PROTOCOL_CONFIG_TRACE_H

#include <stddef.h>
#include <stdint.h>

#include <porter/protocol/config_report.h>

struct cJSON;

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /** トレース設定ファイルの拡張子。 */
#define POTR_TRACE_CONFIG_EXTENSION ".trace.jsonc"

    /** トレースの詳細度。 */
    typedef enum potr_trace_verbosity
    {
        POTR_TRACE_VERBOSITY_METADATA = 0, /**< メタデータのみ。 */
        POTR_TRACE_VERBOSITY_HEAD_N = 1,   /**< 先頭 N バイト。 */
        POTR_TRACE_VERBOSITY_FULL = 2      /**< 全文。 */
    } potr_trace_verbosity;

    /** 本文の保存を許可するパケット種別のビットマスク。 */
    typedef enum potr_trace_body_type
    {
        POTR_TRACE_BODY_PING = 0x01,         /**< PING の本文を許可。 */
        POTR_TRACE_BODY_REPORT = 0x02,       /**< REPORT の本文を許可。 */
        POTR_TRACE_BODY_FLOW_CONTROL = 0x04, /**< FLOW_CONTROL の本文を許可。 */
        POTR_TRACE_BODY_HANDSHAKE = 0x08     /**< HANDSHAKE の本文を許可。 */
    } potr_trace_body_type;

    /** トレース設定項目。サービスごとの設定。 */
    typedef struct potr_trace_service_config
    {
        int enabled;                  /**< 記録の有効・無効。0 は無効。省略時は有効。 */
        potr_trace_verbosity verbosity; /**< 詳細度。 */
        uint32_t head_size;             /**< 先頭から保存するバイト数 (1-65411)。verbosity が HEAD_N のときに使用。 */
        uint32_t allow_body_types;    /**< 本文の保存を許可する種別のビットマスク。 */
        int plaintext;                /**< 平文で記録する指定。0 は暗号化のまま。 */
        uint32_t pad1;                /**< 明示的アラインメントです。0 を指定します。 */
        const char *output_dir;       /**< 保存先ディレクトリの絶対パス。記録を有効にする場合は必須。 */
        uint64_t file_size_limit;     /**< ファイル 1 個の容量上限 (バイト)。既定は 64 MiB。 */
        uint32_t generations;         /**< 保存世代数。既定は 10。 */
        uint32_t pad2;                /**< 明示的アラインメントです。0 を指定します。 */
        uint64_t buffer_limit;        /**< 未出力記録のメモリ上限 (バイト)。既定は 16 MiB。 */
        uint64_t min_free_space;      /**< 保存先の空き容量の下限 (バイト)。0 は監視しない。既定は 1 GiB。 */
    } potr_trace_service_config;

    /** トレース設定ファイルの検証結果を保持する読み込み所有物。 */
    typedef struct potr_internal_trace_config_owned
    {
        struct cJSON *document;         /**< JSON 文書の所有権。 */
        potr_trace_service_config *configs; /**< サービスごとの設定配列 (所有)。 */
        int64_t *service_ids;           /**< サービス ID 配列 (所有)。 */
        size_t count;                   /**< 設定の件数。 */
    } potr_internal_trace_config_owned;

    /**
     *  @brief          サービス設定ファイルのパスからトレース設定ファイルのパスを導出します。
     *  @param[in]      config_path サービス設定ファイルのパス (NUL 終端)。
     *  @param[out]     trace_path_out トレース設定ファイルのパス格納先。呼び出し元で cplat_free()。
     *  @return         成功時は POTR_OK、パスが長すぎる場合は POTR_ERR_INVALID_ARGUMENT、
     *                  メモリ不足時は POTR_ERR_OUT_OF_MEMORY、config_path が NULL なら POTR_ERR_INVALID_ARGUMENT。
     *  @note           末尾の .json または .jsonc を大文字小文字を区別せず除去し、.trace.jsonc を付加します。
     */
    extern int potr_internal_trace_config_derive_path(const char *config_path, char **trace_path_out);

    /**
     *  @brief          トレース設定ファイルを読み込んで検証します。
     *  @param[in]      trace_path トレース設定ファイルのパス。
     *  @param[in,out]  reporter   誤り報告先。NULL 可。
     *  @return         誤りがなければ POTR_OK、解析失敗や誤りがあれば POTR_ERR_INVALID_CONFIG、
     *                  ファイル読み込み失敗なら POTR_ERR_IO、メモリ不足なら POTR_ERR_OUT_OF_MEMORY。
     */
    extern int potr_internal_trace_config_validate(const char *trace_path, potr_internal_config_reporter *reporter);

    /**
     *  @brief          解析済みの専用ファイルから、指定したサービスの記録設定だけを検査して取り出します。
     *  @param[in]      root        専用ファイルを解析した JSON ツリー。NULL は不可です。
     *  @param[in]      service_id  自分が開いたサービス ID。
     *  @param[in,out]  reporter    誤り報告先。NULL 可。
     *  @param[out]     config_out  記録設定の格納先。NULL は不可です。項目がない場合と失敗時は既定値を格納します。\n
     *                              output_dir は @p root が所有する文字列を指します。
     *                              @p root を解放した後に使う場合は、呼び出し元で複製してください。
     *  @param[out]     found_out   サービスの項目がある場合は 1、ない場合は 0 を格納します。NULL は不可です。
     *  @return         誤りがなければ POTR_OK (項目がない場合を含みます)、最上位がオブジェクトでない場合、
     *                  自分のサービスの項目が重複する場合、項目に誤りがある場合は POTR_ERR_INVALID_CONFIG、
     *                  引数が NULL の場合は POTR_ERR_INVALID_ARGUMENT、メモリ不足なら POTR_ERR_OUT_OF_MEMORY。
     *
     *  ほかのサービスの項目と、サービス ID として解釈できないキーは検査しません。\n
     *  項目のキーは、サービス ID の正規の 10 進表記と一致するものだけを自分の項目として扱います。
     */
    extern int potr_internal_trace_config_decode_service(const struct cJSON *root, int64_t service_id,
                                                         potr_internal_config_reporter *reporter,
                                                         potr_trace_service_config *config_out, int *found_out);

    /**
     *  @brief          トレース設定の既定値を設定します。
     *  @param[out]     config 初期化先。
     */
    extern void potr_internal_trace_config_init_defaults(potr_trace_service_config *config);

    /**
     *  @brief          読み込み所有物を解放します。
     *  @param[in,out]  owned 解放対象。NULL は無処理。
     */
    extern void potr_internal_trace_config_owned_dispose(potr_internal_trace_config_owned *owned);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_PROTOCOL_CONFIG_TRACE_H */
