/**
 *******************************************************************************
 *  @file           trace_file.h
 *  @brief          通信記録の記録ファイルの作成、書き込み、世代管理を提供します。
 *
 *  記録ファイルは、所有者だけが読み書きできる権限で新規に作成します。\n
 *  ファイル名は `porter-trace-<サービス ID>-<サービスを開いた UTC>-<プロセス ID>-<連番>.pcapng` です。
 *  サービスを開くたびに名前が変わり、同名のファイルがある場合は連番を進めて別名で作成します。\n
 *  世代の切り替えで削除するのは、今回のサービスの起動で作成したファイルだけです。
 *
 *  本ヘッダーの関数は診断出力へ出力しません。失敗の理由は、呼び出し元が戻り値と詳細から出力します。
 *
 *******************************************************************************
 */

#ifndef POTR_TRACE_TRACE_FILE_H
#define POTR_TRACE_TRACE_FILE_H

#include <stddef.h>
#include <stdint.h>

#include <cplat/base/error.h>
#include <cplat/clock/utc_time.h>
#include <cplat/crt/file.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

/** 記録ファイル名の、連番より前の部分の長さの上限 [byte] (NUL 終端を含む)。 */
#define POTR_TRACE_FILE_STEM_SIZE ((size_t)96U)

    /** 今回のサービスの起動で作成した記録ファイル 1 個です。 */
    typedef struct potr_internal_trace_file_generation
    {
        char *path;    /**< 記録ファイルのパス (所有)。 */
        uint64_t size; /**< 書き込んだ長さ [byte]。 */
    } potr_internal_trace_file_generation;

    /** 記録ファイルと世代の管理情報です。メンバーは本ヘッダーの関数だけで書き換えます。 */
    typedef struct potr_internal_trace_file
    {
        cplat_file file;                                  /**< 書き込み中の記録ファイル。 */
        potr_internal_trace_file_generation *generations; /**< 作成した世代の配列 (所有)。古い順で、末尾が最新です。 */
        size_t generation_count;                          /**< 世代の件数。 */
        size_t generation_capacity;                       /**< 配列の容量。 */
        uint64_t written;                                 /**< 書き込み中のファイルへ書き込んだ長さ [byte]。 */
        uint32_t next_sequence;                           /**< 次に作成するファイルの連番。 */
        int is_open;                                      /**< 記録ファイルを開いている間は 0 以外。 */
        char stem[POTR_TRACE_FILE_STEM_SIZE];             /**< ファイル名の、連番より前の部分。 */
    } potr_internal_trace_file;

    /**
     *  @brief          管理情報を初期化します。ファイルは作成しません。
     *  @param[out]     file        初期化する管理情報。NULL は不可です。
     *  @param[in]      service_id  サービス ID。
     *  @param[in]      opened_at   サービスを開いた時刻 (UTC)。NULL は不可です。
     *  @return         POTR_OK、POTR_ERR_INVALID_ARGUMENT、または POTR_ERR_UNKNOWN。
     */
    extern int potr_internal_trace_file_init(potr_internal_trace_file *file, int64_t service_id,
                                             const cplat_utc_time *opened_at);

    /**
     *  @brief          管理情報を破棄します。開いているファイルは閉じます。作成済みのファイルは削除しません。
     *  @param[in,out]  file  破棄する管理情報。NULL は無処理です。
     */
    extern void potr_internal_trace_file_dispose(potr_internal_trace_file *file);

    /**
     *  @brief          次の世代の記録ファイルを新規に作成し、pcapng の先頭のブロックを書きます。
     *  @param[in,out]  file                  管理情報。NULL は不可です。
     *  @param[in]      output_dir            保存先のディレクトリ。NULL は不可です。作成はしません。
     *  @param[in]      file_size_limit       ファイル 1 個の容量の上限 [byte]。
     *  @param[in]      generations           保存世代数 (書き込み中を含む)。
     *  @param[out]     remove_failures_out   古い世代の削除に失敗した件数。NULL 可。
     *  @param[out]     detail_out            失敗の詳細。NULL 可。
     *  @return         POTR_OK、POTR_ERR_IO、POTR_ERR_OUT_OF_MEMORY、または POTR_ERR_UNKNOWN。
     *
     *  開いているファイルは先に閉じます。\n
     *  作成の前に、作成後の世代の件数が @p generations 以下になり、閉じた世代の合計の長さが
     *  @p file_size_limit × (@p generations - 1) 以下になるまで、古い世代から削除します。
     *  容量の上限や保存世代数を引き下げた場合も、この時点で上限を満たします。\n
     *  権限を設定できない場合と確かめられない場合は、作成したファイルを残さずに失敗します。
     */
    extern int potr_internal_trace_file_open_next(potr_internal_trace_file *file, const char *output_dir,
                                                  uint64_t file_size_limit, uint32_t generations,
                                                  size_t *remove_failures_out, cplat_error *detail_out);

    /**
     *  @brief          書き込み中の記録ファイルへ、次の書き込みの前に世代の切り替えが要るかを返します。
     *  @param[in]      file             管理情報。NULL は不可です。
     *  @param[in]      next_length      次に書き込む長さ [byte]。
     *  @param[in]      file_size_limit  ファイル 1 個の容量の上限 [byte]。
     *  @return         書き込むと上限を超える場合は 1、それ以外は 0。
     *                  記録を 1 件も書いていないファイルでは、上限を超えても 0 を返します。
     */
    extern int potr_internal_trace_file_needs_rotation(const potr_internal_trace_file *file, size_t next_length,
                                                       uint64_t file_size_limit);

    /**
     *  @brief          書き込み中の記録ファイルへ書き込みます。
     *  @param[in,out]  file        管理情報。記録ファイルを開いている必要があります。NULL は不可です。
     *  @param[in]      data        書き込む内容。NULL は不可です。
     *  @param[in]      length      書き込む長さ [byte]。
     *  @param[out]     detail_out  失敗の詳細。NULL 可。
     *  @return         POTR_OK、または POTR_ERR_IO。
     */
    extern int potr_internal_trace_file_write(potr_internal_trace_file *file, const void *data, size_t length,
                                              cplat_error *detail_out);

    /**
     *  @brief          書き込み中の記録ファイルを閉じます。開いていない場合は何もしません。
     *  @param[in,out]  file        管理情報。NULL は不可です。
     *  @param[out]     detail_out  失敗の詳細。NULL 可。
     *  @return         POTR_OK、または POTR_ERR_IO。
     */
    extern int potr_internal_trace_file_close(potr_internal_trace_file *file, cplat_error *detail_out);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_TRACE_TRACE_FILE_H */
