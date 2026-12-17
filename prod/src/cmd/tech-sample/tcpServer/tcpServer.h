/**
 *******************************************************************************
 *  @file           tcpServer.h
 *  @brief          TCP サーバー サンプルの共通インターフェイスを宣言します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/17
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef TCP_SERVER_PRIVATE_H
#define TCP_SERVER_PRIVATE_H

#include <assert.h>
#include <limits.h>
#include <stdint.h>

#include <cplat/base/platform.h>

/*
 * ============================================================
 *  プラットフォーム抽象化
 *  handle_client_session() が ClientFd / get_pid() / client_recv() 等を
 *  プラットフォームを意識せずに使えるようにする。
 * ============================================================
 */

#if defined(PLATFORM_LINUX)

    #include <sys/types.h>
    #include <unistd.h>

    #include <cplat/crt/unistd.h>

/** クライアント ソケットの型。Linux では int、Windows では SOCKET。 */
typedef int ClientFd;

/** プロセス ID の型。Linux では pid_t、Windows では DWORD。 */
typedef pid_t PidType;

    /** 現在のプロセス ID を取得します。 */
    #define get_pid() ((PidType)getpid())
    /** クライアントからデータを受信します。 */
    #define client_recv(fd, buf, size) read((fd), (buf), (size))
    /** クライアントへデータを送信します。 */
    #define client_send(fd, buf, size) write((fd), (buf), (size))
    /** クライアント ソケットを閉じます。 */
    #define client_close(fd) cplat_close((fd), NULL)

#elif defined(PLATFORM_WINDOWS)

    #include <cplat/base/windows_sdk.h>

/** クライアント ソケットの型。Linux では int、Windows では SOCKET。 */
typedef SOCKET ClientFd;

/** プロセス ID の型。Linux では pid_t、Windows では DWORD。 */
typedef DWORD PidType;

    /** 現在のプロセス ID を取得します。 */
    #define get_pid()                 ((PidType)GetCurrentProcessId())
    /** クライアントからデータを受信します。 */
    #define client_recv(fd, buf, size) recv((fd), (buf), (int)(size), 0)
    /** クライアントへデータを送信します。 */
    #define client_send(fd, buf, size) send((fd), (buf), (int)(size), 0)
    /** クライアント ソケットを閉じます。 */
    #define client_close(fd)          closesocket(fd)

#endif /* PLATFORM_ */

/*
 * ============================================================
 *  共通定数
 * ============================================================
 */

/** 有効なポート番号の下限。 */
#define PORT_MIN 1
/** 有効なポート番号の上限 (16 bit の範囲)。 */
#define PORT_MAX UINT16_MAX
/** デフォルト待ち受けポート番号。 */
#define DEFAULT_PORT 8080
/** デフォルト prefork ワーカー数。 */
#define DEFAULT_WORKERS 4
/** デフォルト 1 ワーカーあたりの同時接続数。 */
#define DEFAULT_CONNS_PER_WORKER 1
/** 1 ワーカーあたりの同時接続数のうち、逐次処理モードを表す値。2 以上は多重処理モードになる。 */
#define CONNS_PER_WORKER_SEQUENTIAL 1
/** 送受信バッファー サイズ [byte]。 */
#define BUFFER_SIZE 1024U
/** listen() に指定する backlog (接続を待たせるキューの長さ)。 */
#define LISTEN_BACKLOG 128

static_assert((DEFAULT_PORT >= PORT_MIN) && (DEFAULT_PORT <= PORT_MAX), "tcpServer: DEFAULT_PORT out of range");
static_assert(DEFAULT_WORKERS >= 1, "tcpServer: DEFAULT_WORKERS must be at least 1");
static_assert(DEFAULT_CONNS_PER_WORKER >= 1, "tcpServer: DEFAULT_CONNS_PER_WORKER must be at least 1");
static_assert((BUFFER_SIZE >= 2U) && (BUFFER_SIZE <= (size_t)INT_MAX), "tcpServer: BUFFER_SIZE invalid");

/*
 * ============================================================
 *  共通型定義
 * ============================================================
 */

/**
 *  @brief          サーバー動作モード。
 */
typedef enum
{
    MODE_PREFORK = 0, /**< プリフォーク モード (デフォルト)。 */
    MODE_FORK = 1     /**< 接続ごと fork モード。 */
} ServerMode;

/**
 *  @brief          セッション処理関数の型。
 *
 *  クライアント ソケットを受け取り、通信処理を行い、ソケットを閉じます。
 */
typedef void (*ClientSessionFn)(ClientFd fd);

/**
 *  @brief          登録済みセッション処理関数。
 *
 *  platform_init() で設定します。
 */

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    extern ClientSessionFn g_session_fn;

    /*
     * ============================================================
     *  関数プロトタイプ
     * ============================================================
     */

    /* --- 共通実装 (tcpServer.c) --- */

    /**
 *  @brief          TCP 通信メイン ループ (デフォルト実装)。
 *  @param[in]      fd クライアント ソケット。
 *
 *  受信したデータをそのまま返します。クライアントが切断すると戻ります。
 *  ソケットは本関数内で閉じます。fork モード・prefork モード共用。
 */
    void handle_client_session(ClientFd fd);

    /* --- プラットフォーム フック (各プラットフォーム ファイルで実装) --- */

    /**
 *  @brief          プラットフォーム初期化 (Windows は WSAStartup、Linux は SIGPIPE を無視する設定)。
 *  @param[in]      session_fn セッション処理関数。g_session_fn に保存されます。
 *
 *  Linux では SIGPIPE を SIG_IGN にします。fork した子とワーカーも設定を引き継ぐため、
 *  相手が切断した後の送信はプロセスを終了させず、送信の失敗 (EPIPE) として扱われます。
 */
    void platform_init(ClientSessionFn session_fn);

    /**
 *  @brief          プラットフォーム後処理 (Windows は WSACleanup、Linux は no-op)。
 */
    void platform_cleanup(void);

    /**
 *  @brief          内部起動引数を処理します。
 *  @param[in]      argc コマンド ライン引数の数。
 *  @param[in]      argv コマンド ライン引数の配列。
 *  @return         内部起動引数を処理した場合は 1、通常起動の場合は 0 を返します。
 *
 *  Windows では `--child <handle>` / `--worker <pipe>` を検出して処理します。
 *  Linux では常に 0 を返します。
 */
    int dispatch_internal_args(int argc, char *argv[]);

    /**
 *  @brief          fork モードのサーバーを起動します。
 *  @param[in]      port 待ち受けポート番号。
 *
 *  @attention      待ち受けの準備、または実行ファイルのパスの取得 (Windows) に失敗した場合は、
 *                  cplat_exit() でプロセスを終了します。
 */
    void run_fork_server(int port);

    /**
 *  @brief          prefork モードのサーバーを起動します。
 *  @param[in]      port             待ち受けポート番号。
 *  @param[in]      num_workers      事前生成するワーカー プロセス数。
 *  @param[in]      conns_per_worker 1 ワーカーあたりの同時接続数。
 *                                   1 の場合は従来の逐次処理。
 *                                   2 以上の場合はイベント駆動型の多重接続処理。
 *
 *  @attention      待ち受けの準備、またはワーカーの起動に失敗した場合は、cplat_exit() でプロセスを終了します。
 *                  Windows では、ワーカーの空きと受領を通知するイベントの操作に失敗した場合も終了します。
 */
    void run_prefork_server(int port, int num_workers, int conns_per_worker);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* TCP_SERVER_PRIVATE_H */
