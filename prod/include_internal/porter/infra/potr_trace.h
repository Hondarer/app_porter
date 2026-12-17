/**
 *******************************************************************************
 *  @file           potr_trace.h
 *  @brief          porter の内部トレースに使用するマクロを定義します。
 *  @author         Tetsuo Honda
 *  @date           2026/04/19
 *  @version        1.0.0
 *
 *  porter ライブラリ内部でのみ使用するログ出力マクロを定義します。\n
 *  ライブラリ外部には公開しません。\n
 *  公開 API は porter.h の potr_tracer_get() を参照してください。
 *
 *  使用方法:
    @code{.c}
    POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,  "service_id=%" PRId64 " opened", service_id);
    POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "socket bind failed: port=%u", port);
    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "PING sent: seq=%u", seq);
    @endcode
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *  @hideincludedbygraph
 *
 *******************************************************************************
 */

/*
 * このヘッダーは多数のソース ファイルから参照されるため、
 * @hideincludedbygraph によって "Included by" グラフを無効にする。
 */

#ifndef POTR_TRACE_H
#define POTR_TRACE_H

#include <cplat/base/attribute.h>
#include <cplat/trace/tracer.h>
#include <cplat/base/error.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
     *  @brief          グローバル トレーサー ハンドルを返します (初回呼び出し時に lazy create)。
     *  @return         成功時は共有ハンドル、生成できない場合と cplat の終了処理の開始後は NULL を返します。
     *
     *  本関数を直接呼び出さず、POTR_TRACE マクロを使用してください。
     *  生成に失敗した後の呼び出しでは、再度の生成を試みます。
     *  成功後は同じハンドルを返し、利用側はハンドルを破棄しません。\n
     *  cplat の終了処理 (cplat_exit() や通常の終了) の開始後は NULL を返し、再生成しません。
     *  POTR_TRACE は NULL のハンドルへの出力を無視します。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    cplat_tracer *potr_internal_trace_get(void);

    /**
     *  @brief          ソケット失敗の文脈と詳細情報を共通形式で出力します。
     *  @param[in]      file   呼び出し元のソース ファイル名。
     *  @param[in]      line   呼び出し元の行番号。
     *  @param[in]      level  トレース レベル。
     *  @param[in]      detail ソケット エラーの詳細情報。NULL 不可。
     *  @param[in]      format 操作名やサービス ID を組み立てる printf 形式文字列。NULL 不可。
     *  @param[in]      ...    @p format に対応する引数。
     *
     *  本関数を直接呼び出さず、POTR_TRACE_SOCKET_FAILURE マクロを使用してください。\n
     *  発生位置を呼び出し元のものとして記録するため、file と line を引数で受け取ります。
     */
    void potr_internal_trace_socket_failure_at(const char *file, int line, cplat_trace_level level,
                                               const cplat_error *detail, CPLAT_PRINTF_FORMAT_STRING const char *format,
                                               ...) CPLAT_PRINTF_FORMAT(5, 6);

/**
 *  @brief          porter 内部ログ出力マクロ。
 *
 *  __FILE__ と __LINE__ を自動付加する cplat_tracer_writef() マクロを呼び出します。\n
 *  トレーサーが未 start の場合は無視されます。\n
 *  level には cplat_trace_level の値を指定してください。\n
 *  出力の結果 (戻り値) は返しません。式の値として使えません。\n
 *  出力の失敗で処理を変える必要がある場合は、本マクロではなく cplat_tracer_writef() を直接呼んでください。
 *
 *  @par            例
    @code{.c}
    POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,    "potr_service_open: service_id=%" PRId64 "", service_id);
    POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING, "NACK received: seq=%u", seq);
    POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,   "socket() failed");
    @endcode
 */
/* トレースは補助の記録であり、出力の失敗で処理を変えないため、戻り値は明示的に破棄する。 */
#define POTR_TRACE(level, ...) ((void)cplat_tracer_writef(potr_internal_trace_get(), (level), NULL, __VA_ARGS__))

/**
 *  @brief          ソケット失敗をトレースするマクロ。
 *
 *  文脈の書式に続けて、詳細情報のドメイン、OS 固有コード、メッセージを出力します。\n
 *  発生位置は本マクロを記述したファイルと行になります。
 *
 *  @par            例
    @code{.c}
    POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_ERROR, &detail, "bind failed");
    POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_VERBOSE, &detail,
                              "connect_thread[service_id=%" PRId64 " path=%d]: connect() failed", service_id, path_idx);
    @endcode
 */
#define POTR_TRACE_SOCKET_FAILURE(level, detail, ...) \
    potr_internal_trace_socket_failure_at(__FILE__, __LINE__, (level), (detail), __VA_ARGS__)

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_TRACE_H */
