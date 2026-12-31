/**
 *******************************************************************************
 *  @file           potr_socket_io.c
 *  @brief          非ブロッキング ソケット通信と TCP 接続世代の制御ヘルパーを実装します。
 *  @author         Tetsuo Honda
 *  @date           2026/11/24
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <assert.h>
#include <string.h>

#include <cplat/base/error.h>
#include <cplat/base/result.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/socket.h>
#include <cplat/sync/atomic.h>
#include <cplat/sync/sync.h>

#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/infra/potr_result.h>
#include <porter/infra/potr_send_limiter.h>
#include <porter/infra/potr_send_queue.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/infra/potr_udp_send_refusal.h>
#include <porter/potr_block.h>
#include <porter/protocol/packet.h>

/** 相手が閉じるのを待つ間に読んで捨てるデータを、1 回に受け取る大きさ [byte]。 */
#define TCP_DRAIN_READ_SIZE 4096U

static_assert(POTR_UDP_SEND_TIMEOUT_MS > 0U, "porter: UDP send timeout must be positive");
static_assert(POTR_TCP_SEND_WAIT_SLICE_MS > 0U, "porter: TCP send wait slice must be positive");

/** UDP の 1 つのデータグラムの送り方です。 */
typedef enum udp_send_kind
{
    UDP_SEND_KIND_NORMAL, /**< FIN 以外。閉塞している宛先へは送らない。閉じる期限を過ぎた後は、送信の空きを待たない。 */
    UDP_SEND_KIND_FIN,    /**< 終了を知らせる FIN。閉塞している宛先へは送らない。閉じる期限を過ぎても、空きを待つ。 */
    UDP_SEND_KIND_BLOCK_FIN /**< 閉塞を知らせる FIN。閉塞している宛先へ送る。閉じる期限を過ぎても、空きを待つ。 */
} udp_send_kind;

static int close_deadline_remaining(const cplat_monotonic_time *deadline, cplat_timespan *remaining_out);
static void discard_until_peer_closes(potr_context *ctx, int path_idx, cplat_socket fd, cplat_socket_watch *watch,
                                      const cplat_monotonic_time *limit);
static int drain_wait_time(potr_context *ctx, int path_idx, const cplat_monotonic_time *limit,
                           cplat_timespan *wait_out);
static cplat_timespan shorter_timespan(cplat_timespan first, cplat_timespan second);
static int udp_sendto(potr_context *ctx, int path_idx, const void *buf, size_t size,
                      const cplat_ipv4_endpoint *endpoint, udp_send_kind kind, cplat_error *detail_out);
static int has_blocked_destination(potr_context *ctx, int path_idx, const cplat_socket_datagram *datagrams,
                                   size_t count);
static int udp_sendto_locked(potr_context *ctx, cplat_socket_watch *watch, const void *buf, size_t size,
                             const cplat_ipv4_endpoint *endpoint, udp_send_kind kind, cplat_error *detail);
static int udp_wait_send_ready(potr_context *ctx, cplat_socket_watch *watch, udp_send_kind kind, int *has_deadline,
                               cplat_monotonic_time *deadline, cplat_error *detail);

/* Doxygen コメントは、宣言に記載 */

void potr_internal_close_deadline_publish(potr_context *ctx)
{
    cplat_monotonic_time now = {0, 0};
    cplat_timespan timeout = {0, 0};
    cplat_monotonic_time deadline = {0, 0};

    if (ctx == NULL)
    {
        return;
    }

    if (cplat_atomic_load_i32(&ctx->close_deadline_active, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        return;
    }

    if (ctx->global.close_timeout.control == POTR_TIME_CONTROL_VALUE)
    {
        timeout = ctx->global.close_timeout.value;
    }

    if (cplat_monotonic_time_now(&now) != CPLAT_OK ||
        cplat_monotonic_time_add_timespan(&now, &timeout, &deadline) != CPLAT_OK)
    {
        /* 単調時刻を取得できない場合でも期限超過扱いとして待機を打ち切る。 */
        deadline = (cplat_monotonic_time){0, 0};
    }

    /*
     * 期限は、サービスを閉じるスレッドだけが 1 回書き、公開済みの印を RELEASE で設定した後は変更しない。
     * 読み取り側は、印を ACQUIRE で確かめた後に、ロックを取得せずに読む。
     */
    ctx->close_deadline_at = deadline;
    cplat_atomic_store_i32(&ctx->close_deadline_active, 1, CPLAT_MEMORY_ORDER_RELEASE);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_close_remaining(potr_context *ctx, int *has_deadline_out, cplat_timespan *remaining_out)
{
    cplat_timespan remaining = cplat_timespan_infinity();
    int has_deadline = 0;
    int result = POTR_OK;

    if (ctx == NULL)
    {
        result = POTR_ERR_INVALID_ARGUMENT;
    }
    else if (cplat_atomic_load_i32(&ctx->close_deadline_active, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        has_deadline = 1;
        result = close_deadline_remaining(&ctx->close_deadline_at, &remaining);

        if (result != POTR_OK)
        {
            /*
             * 呼び出し元は、ここで打ち切りの結果を受け取ると、待機または書き込みをやめる。
             * どのスレッドが打ち切っても閉じる処理の戻り値へ反映できるように、返す前に記録する。
             */
            cplat_atomic_store_i32(&ctx->close_timed_out, 1, CPLAT_MEMORY_ORDER_RELEASE);
        }
    }

    if (has_deadline_out != NULL)
    {
        *has_deadline_out = has_deadline;
    }

    if (remaining_out != NULL)
    {
        *remaining_out = remaining;
    }

    return result;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_close_is_expired(const potr_context *ctx)
{
    cplat_timespan remaining;

    if (cplat_atomic_load_i32(&ctx->close_deadline_active, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        return 0;
    }

    return close_deadline_remaining(&ctx->close_deadline_at, &remaining) != POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_tcp_conn_request_close(potr_context *ctx, int path_idx, uint64_t generation)
{
    if (ctx == NULL || path_idx < 0 || path_idx >= (int)POTR_MAX_PATH)
    {
        return;
    }

    if (ctx->tcp_lifecycle_mutex[path_idx] == NULL)
    {
        return;
    }

    cplat_local_lock_lock(ctx->tcp_lifecycle_mutex[path_idx], cplat_timespan_infinity());

    if (ctx->tcp_conn_generation[path_idx] != 0U &&
        (generation == 0U || ctx->tcp_conn_generation[path_idx] == generation))
    {
        ctx->tcp_conn_closing[path_idx] = 1;
        cplat_atomic_store_i32(&ctx->running[path_idx], 0, CPLAT_MEMORY_ORDER_RELEASE);

        if (ctx->tcp_conn_cancel[path_idx] != NULL)
        {
            /*
             * 有効な cancel オブジェクトへの通知は必ず CPLAT_OK を返し、OS 通知失敗時も
             * 待機側が最大 50 [ms] の内部間隔で解除を検出する契約のため、戻り値は明示的に破棄する。
             */
            (void)cplat_socket_wait_cancel_signal(ctx->tcp_conn_cancel[path_idx], NULL);
        }
    }

    cplat_local_lock_unlock(ctx->tcp_lifecycle_mutex[path_idx]);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_tcp_conn_request_close_all(potr_context *ctx)
{
    int i;

    if (ctx == NULL)
    {
        return;
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        potr_internal_tcp_conn_request_close(ctx, i, 0U);
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_tcp_connect_prep_stop(potr_context *ctx)
{
    int i;

    if (ctx == NULL)
    {
        return;
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        if (ctx->tcp_connect_cancel[i] != NULL)
        {
            /*
             * 有効な cancel オブジェクトへの通知は必ず CPLAT_OK を返し、OS 通知失敗時も
             * 待機側が最大 50 [ms] の内部間隔で解除を検出するため、戻り値は明示的に破棄する。
             */
            (void)cplat_socket_wait_cancel_signal(ctx->tcp_connect_cancel[i], NULL);
        }
    }

    if (ctx->tcp_state_mutex != NULL && ctx->tcp_state_cv != NULL)
    {
        cplat_local_lock_lock(ctx->tcp_state_mutex, cplat_timespan_infinity());
        cplat_condvar_broadcast(ctx->tcp_state_cv);
        cplat_local_lock_unlock(ctx->tcp_state_mutex);
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_tcp_conn_release(potr_context *ctx, int path_idx, uint64_t generation)
{
    cplat_socket fd = CPLAT_INVALID_SOCKET;
    cplat_socket_watch *watch = NULL;
    cplat_socket_wait_cancel *cancel = NULL;
    int is_draining = 0;

    if (ctx == NULL || path_idx < 0 || path_idx >= (int)POTR_MAX_PATH || generation == 0U)
    {
        return;
    }

    if (ctx->tcp_send_mutex[path_idx] == NULL || ctx->tcp_lifecycle_mutex[path_idx] == NULL)
    {
        return;
    }

    /*
     * 送信用ロックを取得して I/O の使用完了を確定し、寿命管理用ロックの下で世代を公開解除してから
     * watch の detach、socket の close、cancel の破棄を行う。
     * 使用中のソケットを別スレッドから閉じない規則に従う。
     * see: https://learn.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-closesocket
     */
    cplat_local_lock_lock(ctx->tcp_send_mutex[path_idx], cplat_timespan_infinity());
    cplat_local_lock_lock(ctx->tcp_lifecycle_mutex[path_idx], cplat_timespan_infinity());

    if (ctx->tcp_conn_generation[path_idx] == generation)
    {
        fd = ctx->tcp_conn_fd[path_idx];
        watch = ctx->tcp_conn_watch[path_idx];
        cancel = ctx->tcp_conn_cancel[path_idx];
        is_draining = (watch != NULL && ctx->tcp_drain_generation[path_idx] == generation);

        ctx->tcp_conn_fd[path_idx] = CPLAT_INVALID_SOCKET;
        ctx->tcp_conn_watch[path_idx] = NULL;
        ctx->tcp_conn_cancel[path_idx] = NULL;
        ctx->tcp_conn_generation[path_idx] = 0U;
        ctx->tcp_conn_closing[path_idx] = 0;
        ctx->tcp_ping_announced[path_idx] = 0;
    }

    cplat_local_lock_unlock(ctx->tcp_lifecycle_mutex[path_idx]);

    if (is_draining)
    {
        /* 公開をやめた後は、ほかのスレッドが使わないため、接続管理スレッドがロックなしで読んで閉じる。 */
        ctx->tcp_drain_fd[path_idx] = fd;
        ctx->tcp_drain_watch[path_idx] = watch;
        fd = CPLAT_INVALID_SOCKET;
        watch = NULL;
    }

    if (watch != NULL)
    {
        cplat_socket_watch_detach(watch);
    }

    if (fd != CPLAT_INVALID_SOCKET)
    {
        cplat_socket_close(fd);
    }

    if (cancel != NULL)
    {
        cplat_socket_wait_cancel_dispose(cancel);
    }

    cplat_local_lock_unlock(ctx->tcp_send_mutex[path_idx]);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_tcp_conn_set_drain_all(potr_context *ctx, int enabled)
{
    int i;

    for (i = 0; i < ctx->n_path; i++)
    {
        cplat_local_lock_lock(ctx->tcp_lifecycle_mutex[i], cplat_timespan_infinity());
        ctx->tcp_drain_generation[i] = (enabled != 0) ? ctx->tcp_conn_generation[i] : 0U;
        cplat_local_lock_unlock(ctx->tcp_lifecycle_mutex[i]);
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_tcp_conn_drain(potr_context *ctx, int path_idx)
{
    const cplat_socket fd = ctx->tcp_drain_fd[path_idx];
    cplat_socket_watch *watch = ctx->tcp_drain_watch[path_idx];
    cplat_timespan timeout = cplat_timespan_zero();
    cplat_monotonic_time now;
    cplat_monotonic_time limit;

    if (watch == NULL)
    {
        return;
    }

    if (ctx->global.close_timeout.control == POTR_TIME_CONTROL_VALUE)
    {
        timeout = ctx->global.close_timeout.value;
    }

    if (cplat_monotonic_time_now(&now) == CPLAT_OK &&
        cplat_monotonic_time_add_timespan(&now, &timeout, &limit) == CPLAT_OK)
    {
        /*
         * 未読のデータを残して閉じるか、閉じた後にデータが届くと、接続がリセットされる。
         * 接続がリセットされると、相手が FIN_ACK を失うことがある。相手が閉じた後なら、データは届かない。
         * see: https://www.rfc-editor.org/rfc/rfc9293#section-3.6.1
         */
        discard_until_peer_closes(ctx, path_idx, fd, watch, &limit);
    }

    ctx->tcp_drain_fd[path_idx] = CPLAT_INVALID_SOCKET;
    ctx->tcp_drain_watch[path_idx] = NULL;
    cplat_socket_watch_detach(watch);
    cplat_socket_close(fd);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_udp_sendto(potr_context *ctx, int path_idx, const void *buf, size_t size,
                             const cplat_ipv4_endpoint *endpoint, cplat_error *detail_out)
{
    return udp_sendto(ctx, path_idx, buf, size, endpoint, UDP_SEND_KIND_NORMAL, detail_out);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_udp_sendto_fin(potr_context *ctx, int path_idx, const void *buf, size_t size,
                                 const cplat_ipv4_endpoint *endpoint)
{
    return udp_sendto(ctx, path_idx, buf, size, endpoint, UDP_SEND_KIND_FIN, NULL);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_udp_sendto_block_fin(potr_context *ctx, int path_idx, const void *buf, size_t size,
                                       const cplat_ipv4_endpoint *endpoint)
{
    return udp_sendto(ctx, path_idx, buf, size, endpoint, UDP_SEND_KIND_BLOCK_FIN, NULL);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_udp_sendto_multi(potr_context *ctx, int path_idx, const cplat_socket_datagram *datagrams,
                                   size_t count, int *results_out)
{
    cplat_socket_watch *watch;
    int has_deadline = 0;
    cplat_monotonic_time deadline = {0, 0};
    size_t sent_size = 0U;
    size_t next = 0U;
    size_t i;

    if (ctx == NULL || datagrams == NULL || results_out == NULL || path_idx < 0 || path_idx >= (int)POTR_MAX_PATH ||
        count == 0U || count > CPLAT_SOCKET_SENDTO_MULTI_MAX)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    for (i = 0U; i < count; i++)
    {
        if (datagrams[i].buf == NULL || datagrams[i].endpoint == NULL)
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }
    }

    if (ctx->udp_send_mutex[path_idx] != NULL)
    {
        cplat_local_lock_lock(ctx->udp_send_mutex[path_idx], cplat_timespan_infinity());
    }

    watch = ctx->udp_watch[path_idx];
    if (watch == NULL || ctx->sock[path_idx] == CPLAT_INVALID_SOCKET)
    {
        for (i = 0U; i < count; i++)
        {
            results_out[i] = POTR_ERR_IO;
        }

        next = count;
    }
    else if (has_blocked_destination(ctx, path_idx, datagrams, count))
    {
        for (; next < count; next++)
        {
            cplat_error detail;

            if (potr_internal_block_is_destination_blocked(ctx, path_idx, datagrams[next].endpoint))
            {
                results_out[next] = POTR_ERR_BLOCKED;
                continue;
            }

            results_out[next] = udp_sendto_locked(ctx, watch, datagrams[next].buf, datagrams[next].size,
                                                  datagrams[next].endpoint, UDP_SEND_KIND_NORMAL, &detail);
            potr_internal_udp_send_refusal_note(ctx, path_idx, datagrams[next].endpoint, results_out[next], &detail);
        }
    }

    /* 一括の送信は、送信可能を待って送り直す間も、まだ送っていない先頭から送る。 */
    while (next < count)
    {
        cplat_error detail;
        size_t sent = 0U;
        int send_rc;

        cplat_error_clear(&detail);
        send_rc = cplat_socket_watch_sendto_multi(watch, datagrams + next, count - next, &sent, &detail);
        if (send_rc == CPLAT_OK)
        {
            if (sent > count - next)
            {
                sent = count - next;
            }

            for (i = 0U; i < sent; i++)
            {
                results_out[next + i] = POTR_OK;
                potr_internal_udp_send_refusal_note(ctx, path_idx, datagrams[next + i].endpoint, POTR_OK, &detail);
            }

            next += sent;
            break;
        }

        if (send_rc == CPLAT_ERR_WOULD_BLOCK)
        {
            int wait_result = udp_wait_send_ready(ctx, watch, UDP_SEND_KIND_NORMAL, &has_deadline, &deadline, &detail);

            if (wait_result == POTR_OK)
            {
                /* 待機成功は送信成功を意味しないため、必ず送り直して結果を判定する。 */
                continue;
            }

            /* 期限内に送信可能にならなかった場合と解除された場合は、残りのデータグラムも同じ結果とする。 */
            for (; next < count; next++)
            {
                results_out[next] = wait_result;
                potr_internal_udp_send_refusal_note(ctx, path_idx, datagrams[next].endpoint, wait_result, &detail);
            }

            break;
        }

        results_out[next] = potr_internal_result_from_socket_result(send_rc, &detail);
        potr_internal_udp_send_refusal_note(ctx, path_idx, datagrams[next].endpoint, results_out[next], &detail);
        next++;
        break;
    }

    /*
     * 一括の送信で送れなかった残りは、先頭から順に 1 個ずつの送信で 1 回ずつ試みる。
     * 一括の送信は途中で失敗した理由を返さないため、各データグラムの結果を個別の送信で確かめる。
     */
    for (; next < count; next++)
    {
        cplat_error detail;

        results_out[next] = udp_sendto_locked(ctx, watch, datagrams[next].buf, datagrams[next].size,
                                              datagrams[next].endpoint, UDP_SEND_KIND_NORMAL, &detail);
        potr_internal_udp_send_refusal_note(ctx, path_idx, datagrams[next].endpoint, results_out[next], &detail);
    }

    if (ctx->udp_send_mutex[path_idx] != NULL)
    {
        cplat_local_lock_unlock(ctx->udp_send_mutex[path_idx]);
    }

    for (i = 0U; i < count; i++)
    {
        if (results_out[i] == POTR_OK)
        {
            sent_size += datagrams[i].size;
        }
    }

    potr_internal_count_sent_size(ctx, sent_size);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_tcp_send_all_locked(potr_context *ctx, int path_idx, const void *buf, size_t size, size_t *sent_out,
                                      cplat_error *detail_out)
{
    cplat_socket_watch *watch = NULL;
    cplat_socket_wait_cancel *cancel = NULL;
    uint64_t generation = 0U;
    size_t total_sent = 0U;
    cplat_error detail;
    int result = POTR_OK;

    if (sent_out != NULL)
    {
        *sent_out = 0U;
    }

    if (detail_out != NULL)
    {
        cplat_error_clear(detail_out);
    }

    if (ctx == NULL || (buf == NULL && size > 0U) || path_idx < 0 || path_idx >= (int)POTR_MAX_PATH)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (ctx->tcp_lifecycle_mutex[path_idx] == NULL)
    {
        return POTR_ERR_DISCONNECTED;
    }

    if ((potr_internal_block_service_paths(ctx) & (1U << path_idx)) != 0U)
    {
        return POTR_ERR_BLOCKED;
    }

    cplat_local_lock_lock(ctx->tcp_lifecycle_mutex[path_idx], cplat_timespan_infinity());

    if (ctx->tcp_conn_fd[path_idx] != CPLAT_INVALID_SOCKET && ctx->tcp_conn_watch[path_idx] != NULL &&
        ctx->tcp_conn_generation[path_idx] != 0U && ctx->tcp_conn_closing[path_idx] == 0)
    {
        watch = ctx->tcp_conn_watch[path_idx];
        cancel = ctx->tcp_conn_cancel[path_idx];
        generation = ctx->tcp_conn_generation[path_idx];
    }

    cplat_local_lock_unlock(ctx->tcp_lifecycle_mutex[path_idx]);

    if (watch == NULL || generation == 0U)
    {
        return POTR_ERR_DISCONNECTED;
    }

    while (total_sent < size)
    {
        int has_deadline = 0;
        cplat_timespan remaining = cplat_timespan_infinity();
        int dl_rc;
        int closing = 0;
        size_t chunk_sent = 0U;
        int send_rc;

        cplat_local_lock_lock(ctx->tcp_lifecycle_mutex[path_idx], cplat_timespan_infinity());

        if (ctx->tcp_conn_generation[path_idx] != generation || ctx->tcp_conn_closing[path_idx] != 0)
        {
            closing = 1;
        }

        cplat_local_lock_unlock(ctx->tcp_lifecycle_mutex[path_idx]);

        if (closing != 0)
        {
            result = POTR_ERR_CANCELED;
            break;
        }

        dl_rc = potr_internal_close_remaining(ctx, &has_deadline, &remaining);
        if (dl_rc != POTR_OK)
        {
            potr_internal_tcp_conn_request_close(ctx, path_idx, generation);
            result = dl_rc;
            break;
        }

        cplat_error_clear(&detail);
        send_rc =
            cplat_socket_watch_send(watch, (const uint8_t *)buf + total_sent, size - total_sent, &chunk_sent, &detail);
        if (send_rc == CPLAT_OK)
        {
            total_sent += chunk_sent;

            if (chunk_sent == 0U)
            {
                potr_internal_tcp_conn_request_close(ctx, path_idx, generation);
                result = POTR_ERR_IO;
                break;
            }

            continue;
        }

        if (send_rc == CPLAT_ERR_WOULD_BLOCK)
        {
            cplat_timespan wait = {(int64_t)(POTR_TCP_SEND_WAIT_SLICE_MS / 1000U),
                                   (int64_t)(POTR_TCP_SEND_WAIT_SLICE_MS % 1000U) * INT64_C(1000000)};
            int wait_rc;

            dl_rc = potr_internal_close_remaining(ctx, &has_deadline, &remaining);
            if (dl_rc != POTR_OK)
            {
                potr_internal_tcp_conn_request_close(ctx, path_idx, generation);
                result = dl_rc;
                break;
            }

            if (has_deadline != 0)
            {
                int order = 0;
                if (cplat_timespan_compare(&remaining, &wait, &order) == CPLAT_OK && order < 0)
                {
                    wait = remaining;
                }
            }

            cplat_error_clear(&detail);
            wait_rc = cplat_socket_watch_wait_writable(watch, cancel, wait, &detail);
            if (wait_rc == CPLAT_OK || wait_rc == CPLAT_ERR_TIMEOUT)
            {
                /*
                 * CPLAT_OK は送信可能または切断/エラーの通知であり、送信成功を意味しないため再送信へ戻る。
                 * CPLAT_ERR_TIMEOUT は最大 100 [ms] の内部待機満了であり、先頭で全体期限を再判定する。
                 */
                continue;
            }

            if (detail_out != NULL && cplat_error_is_set(&detail))
            {
                *detail_out = detail;
            }

            potr_internal_tcp_conn_request_close(ctx, path_idx, generation);
            result = potr_internal_result_from_socket_result(wait_rc, &detail);
            break;
        }

        if (detail_out != NULL && cplat_error_is_set(&detail))
        {
            *detail_out = detail;
        }

        potr_internal_tcp_conn_request_close(ctx, path_idx, generation);
        result = potr_internal_result_from_socket_result(send_rc, &detail);
        break;
    }

    if (sent_out != NULL)
    {
        *sent_out = total_sent;
    }

    /* 途中で失敗した場合も、書き込めた分は回線へ出るため、差し引く。 */
    potr_internal_count_sent_size(ctx, total_sent);

    return result;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_tcp_send_block_fin_locked(potr_context *ctx, int path_idx, const void *buf, size_t size)
{
    cplat_socket_watch *watch = NULL;
    cplat_error detail;
    size_t sent = 0U;
    int send_rc;

    cplat_local_lock_lock(ctx->tcp_lifecycle_mutex[path_idx], cplat_timespan_infinity());

    if (ctx->tcp_conn_generation[path_idx] != 0U && ctx->tcp_conn_closing[path_idx] == 0)
    {
        watch = ctx->tcp_conn_watch[path_idx];
    }

    cplat_local_lock_unlock(ctx->tcp_lifecycle_mutex[path_idx]);

    if (watch == NULL)
    {
        return POTR_ERR_DISCONNECTED;
    }

    /* 接続の解放は送信用ロックを取るため、このロックを保持している間、watch は有効である。 */
    cplat_error_clear(&detail);
    send_rc = cplat_socket_watch_send(watch, buf, size, &sent, &detail);
    potr_internal_count_sent_size(ctx, sent);

    if (send_rc != CPLAT_OK || sent != size)
    {
        return POTR_ERR_IO;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_tcp_send_all(potr_context *ctx, int path_idx, const void *buf, size_t size, size_t *sent_out,
                               cplat_error *detail_out)
{
    int result;

    if (ctx == NULL || path_idx < 0 || path_idx >= (int)POTR_MAX_PATH)
    {
        if (sent_out != NULL)
        {
            *sent_out = 0U;
        }

        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (ctx->tcp_send_mutex[path_idx] == NULL)
    {
        if (sent_out != NULL)
        {
            *sent_out = 0U;
        }

        return POTR_ERR_DISCONNECTED;
    }

    cplat_local_lock_lock(ctx->tcp_send_mutex[path_idx], cplat_timespan_infinity());
    result = potr_internal_tcp_send_all_locked(ctx, path_idx, buf, size, sent_out, detail_out);
    cplat_local_lock_unlock(ctx->tcp_send_mutex[path_idx]);

    return result;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_tcp_check_writable(potr_context *ctx, int path_idx)
{
    cplat_socket_watch *watch = NULL;
    cplat_socket_wait_cancel *cancel = NULL;
    int wait_rc;

    if (ctx == NULL || path_idx < 0 || path_idx >= (int)POTR_MAX_PATH)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (ctx->tcp_send_mutex[path_idx] == NULL || ctx->tcp_lifecycle_mutex[path_idx] == NULL)
    {
        return POTR_ERR_DISCONNECTED;
    }

    cplat_local_lock_lock(ctx->tcp_send_mutex[path_idx], cplat_timespan_infinity());
    cplat_local_lock_lock(ctx->tcp_lifecycle_mutex[path_idx], cplat_timespan_infinity());

    if (ctx->tcp_conn_fd[path_idx] != CPLAT_INVALID_SOCKET && ctx->tcp_conn_watch[path_idx] != NULL &&
        ctx->tcp_conn_generation[path_idx] != 0U && ctx->tcp_conn_closing[path_idx] == 0)
    {
        watch = ctx->tcp_conn_watch[path_idx];
        cancel = ctx->tcp_conn_cancel[path_idx];
    }

    cplat_local_lock_unlock(ctx->tcp_lifecycle_mutex[path_idx]);

    if (watch == NULL)
    {
        cplat_local_lock_unlock(ctx->tcp_send_mutex[path_idx]);
        return POTR_ERR_DISCONNECTED;
    }

    wait_rc = cplat_socket_watch_wait_writable(watch, cancel, cplat_timespan_zero(), NULL);
    cplat_local_lock_unlock(ctx->tcp_send_mutex[path_idx]);

    if (wait_rc == CPLAT_ERR_TIMEOUT)
    {
        return POTR_ERR_TIMEOUT;
    }

    if (wait_rc == CPLAT_ERR_CANCELED)
    {
        return POTR_ERR_CANCELED;
    }

    /* その他の結果 (CPLAT_OK または OS 失敗) は続く実際の送信で結果を判定する。 */
    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_tcp_frame_reader_reset(potr_internal_tcp_frame_reader *reader)
{
    if (reader == NULL)
    {
        return;
    }

    reader->received = 0U;
    reader->expected = POTR_PACKET_VERSION_PREFIX_SIZE;
    reader->payload_size = 0U;
    reader->header_done = 0U;
    reader->_pad = 0U;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_tcp_frame_reader_step(potr_internal_tcp_frame_reader *reader, cplat_socket fd, uint8_t *buf,
                                        size_t max_buf, int *complete_out, cplat_error *detail_out)
{
    cplat_error detail;
    size_t n = 0U;
    int rc;

    if (detail_out != NULL)
    {
        cplat_error_clear(detail_out);
    }

    if (complete_out != NULL)
    {
        *complete_out = 0;
    }

    if (reader == NULL || buf == NULL || complete_out == NULL || max_buf < POTR_PACKET_HEADER_SIZE ||
        fd == CPLAT_INVALID_SOCKET)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (reader->expected == 0U || reader->received >= reader->expected)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    cplat_error_clear(&detail);
    rc = cplat_socket_recv(fd, buf + reader->received, reader->expected - reader->received, &n, &detail);
    if (rc == CPLAT_ERR_WOULD_BLOCK)
    {
        return POTR_OK;
    }

    if (rc != CPLAT_OK)
    {
        if (detail_out != NULL && cplat_error_is_set(&detail))
        {
            *detail_out = detail;
        }

        return potr_internal_result_from_socket_result(rc, &detail);
    }

    if (n == 0U)
    {
        return POTR_ERR_EOF;
    }

    reader->received += n;

    if (reader->header_done == 0U && reader->received == POTR_PACKET_VERSION_PREFIX_SIZE)
    {
        uint32_t wire_version;

        memcpy(&wire_version, buf + POTR_PKT_OFF_PROTOCOL_VERSION, POTR_PKT_SIZE_PROTOCOL_VERSION);

        if (cplat_ntoh32(wire_version) != POTR_PROTOCOL_VERSION)
        {
            return POTR_ERR_PROTOCOL;
        }

        reader->header_done = 2U;
        reader->expected = POTR_PACKET_HEADER_SIZE;
    }

    if (reader->header_done == 2U && reader->received == POTR_PACKET_HEADER_SIZE)
    {
        uint16_t wpl;
        uint16_t wire_payload_size;

        memcpy(&wpl, buf + POTR_PACKET_PAYLOAD_SIZE_OFFSET, sizeof(wpl));
        wire_payload_size = cplat_ntoh16(wpl);

        if (POTR_PACKET_HEADER_SIZE + (size_t)wire_payload_size > max_buf)
        {
            return POTR_ERR_PROTOCOL;
        }

        reader->payload_size = wire_payload_size;
        reader->header_done = 1U;
        reader->expected = POTR_PACKET_HEADER_SIZE + (size_t)wire_payload_size;
    }

    if (reader->header_done != 0U && reader->received == reader->expected)
    {
        *complete_out = 1;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_count_sent_size(potr_context *ctx, size_t size)
{
    if (size == 0U || potr_internal_send_limiter_is_enabled(&ctx->send_limiter) == 0)
    {
        return;
    }

    if (potr_internal_send_limiter_consume(&ctx->send_limiter, size) != POTR_OK)
    {
        cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
    }
}

/*
 * 絶対期限までの残り時間を求める。期限内の場合だけ POTR_OK を返す。
 * 期限の超過は POTR_ERR_TIMEOUT、期限を判定できない場合は POTR_ERR_IO を返し、どちらも残り時間を 0 とする。
 */
static int close_deadline_remaining(const cplat_monotonic_time *deadline, cplat_timespan *remaining_out)
{
    cplat_monotonic_time now;
    int order = 0;

    *remaining_out = cplat_timespan_zero();

    if (cplat_monotonic_time_now(&now) != CPLAT_OK || cplat_monotonic_time_compare(&now, deadline, &order) != CPLAT_OK)
    {
        return POTR_ERR_IO;
    }

    if (order >= 0)
    {
        return POTR_ERR_TIMEOUT;
    }

    if (cplat_monotonic_time_difference(deadline, &now, remaining_out) != CPLAT_OK)
    {
        *remaining_out = cplat_timespan_zero();
        return POTR_ERR_IO;
    }

    return POTR_OK;
}

/*
 * 相手が閉じるか、drain_wait_time() が打ち切りを返すまで、届いたデータを読んで捨てる。
 * 先に読み、読めるデータがない場合だけ待つ。Windows の受信の知らせは、次に受信を呼び出すまで 1 度しか届かず、
 * 閉じる要求による待機の解除と重なると失われる。先に待つと、すでに届いているデータと相手が閉じたことに気付けない。
 * see: https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-wsaeventselect
 */
static void discard_until_peer_closes(potr_context *ctx, int path_idx, cplat_socket fd, cplat_socket_watch *watch,
                                      const cplat_monotonic_time *limit)
{
    uint8_t buf[TCP_DRAIN_READ_SIZE];
    cplat_timespan wait;

    while (drain_wait_time(ctx, path_idx, limit, &wait) == POTR_OK)
    {
        unsigned char ready = 0U;
        size_t received = 0U;
        int result = cplat_socket_recv(fd, buf, sizeof(buf), &received, NULL);

        if (result == CPLAT_OK && received > 0U)
        {
            continue;
        }

        if (result != CPLAT_ERR_WOULD_BLOCK)
        {
            return;
        }

        /* 接続の解除オブジェクトは、閉じる要求で通知済みのため、待機に使わない。 */
        result = cplat_socket_watch_wait_readable_multi(&watch, 1U, NULL, wait, &ready, NULL);

        if (result != CPLAT_OK && result != CPLAT_ERR_TIMEOUT)
        {
            return;
        }
    }
}

/*
 * 相手が閉じるのを待ち続けてよい場合は、次に待つ時間を *wait_out に格納して POTR_OK を返す。打ち切る場合は、その理由を返す。
 * 閉塞、異常、自局の閉じる処理の開始は、この待機を起こさないため、POTR_TCP_SEND_WAIT_SLICE_MS ごとに確かめる。
 * 自局の閉じる処理の期限による打ち切りでは、失われるデータがないため、close_timed_out を設定しない。
 */
static int drain_wait_time(potr_context *ctx, int path_idx, const cplat_monotonic_time *limit, cplat_timespan *wait_out)
{
    const cplat_timespan slice = {(int64_t)(POTR_TCP_SEND_WAIT_SLICE_MS / 1000U),
                                  (int64_t)(POTR_TCP_SEND_WAIT_SLICE_MS % 1000U) * INT64_C(1000000)};
    const int fatal_error = cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE);
    cplat_timespan remaining;
    int result;

    *wait_out = slice;

    if (fatal_error != POTR_OK)
    {
        return fatal_error;
    }

    if ((potr_internal_block_service_paths(ctx) & (1U << path_idx)) != 0U)
    {
        return POTR_ERR_BLOCKED;
    }

    result = close_deadline_remaining(limit, &remaining);
    if (result != POTR_OK)
    {
        return result;
    }

    *wait_out = shorter_timespan(*wait_out, remaining);

    if (cplat_atomic_load_i32(&ctx->close_deadline_active, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        result = close_deadline_remaining(&ctx->close_deadline_at, &remaining);
        if (result != POTR_OK)
        {
            return result;
        }

        *wait_out = shorter_timespan(*wait_out, remaining);
    }

    return POTR_OK;
}

/* 短い方の時間幅を返す。比較できない場合は first を返す。 */
static cplat_timespan shorter_timespan(cplat_timespan first, cplat_timespan second)
{
    int order = 0;

    if (cplat_timespan_compare(&second, &first, &order) == CPLAT_OK && order < 0)
    {
        return second;
    }

    return first;
}

/*
 * potr_internal_udp_sendto()、potr_internal_udp_sendto_fin()、potr_internal_udp_sendto_block_fin() の共通の処理。
 */
static int udp_sendto(potr_context *ctx, int path_idx, const void *buf, size_t size,
                      const cplat_ipv4_endpoint *endpoint, udp_send_kind kind, cplat_error *detail_out)
{
    cplat_socket_watch *watch;
    int result;

    if (detail_out != NULL)
    {
        cplat_error_clear(detail_out);
    }

    if (ctx == NULL || buf == NULL || endpoint == NULL || path_idx < 0 || path_idx >= (int)POTR_MAX_PATH)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (ctx->udp_send_mutex[path_idx] != NULL)
    {
        cplat_local_lock_lock(ctx->udp_send_mutex[path_idx], cplat_timespan_infinity());
    }

    watch = ctx->udp_watch[path_idx];
    if (watch == NULL || ctx->sock[path_idx] == CPLAT_INVALID_SOCKET)
    {
        result = POTR_ERR_IO;
    }
    else if (kind != UDP_SEND_KIND_BLOCK_FIN && potr_internal_block_is_destination_blocked(ctx, path_idx, endpoint))
    {
        result = POTR_ERR_BLOCKED;
    }
    else
    {
        cplat_error detail;

        result = udp_sendto_locked(ctx, watch, buf, size, endpoint, kind, &detail);
        potr_internal_udp_send_refusal_note(ctx, path_idx, endpoint, result, &detail);

        if (detail_out != NULL && result != POTR_OK)
        {
            *detail_out = detail;
        }
    }

    if (ctx->udp_send_mutex[path_idx] != NULL)
    {
        cplat_local_lock_unlock(ctx->udp_send_mutex[path_idx]);
    }

    if (result == POTR_OK)
    {
        potr_internal_count_sent_size(ctx, size);
    }

    return result;
}

/* 送信する宛先の中に、閉塞しているものがあるかを返す。 */
static int has_blocked_destination(potr_context *ctx, int path_idx, const cplat_socket_datagram *datagrams,
                                   size_t count)
{
    size_t i;

    for (i = 0U; i < count; i++)
    {
        if (potr_internal_block_is_destination_blocked(ctx, path_idx, datagrams[i].endpoint))
        {
            return 1;
        }
    }

    return 0;
}

/*
 * 登録済み UDP ソケットへ、1 つのデータグラムを全量送信する。呼び出し元は udp_send_mutex[path_idx] を保持する。
 * CPLAT_ERR_WOULD_BLOCK の場合は、最初の試行から POTR_UDP_SEND_TIMEOUT_MS の絶対期限内で待機と再試行を繰り返す。
 * 結果は potr_internal_udp_sendto() と同じである。*detail には失敗の詳細を格納し、OS のエラーがない場合は未設定にする。
 */
static int udp_sendto_locked(potr_context *ctx, cplat_socket_watch *watch, const void *buf, size_t size,
                             const cplat_ipv4_endpoint *endpoint, udp_send_kind kind, cplat_error *detail)
{
    int has_deadline = 0;
    cplat_monotonic_time deadline = {0, 0};
    int result;

    for (;;)
    {
        size_t sent = 0U;
        int send_rc;

        cplat_error_clear(detail);
        send_rc = cplat_socket_watch_sendto(watch, buf, size, endpoint, &sent, detail);
        if (send_rc == CPLAT_OK)
        {
            if (sent != size)
            {
                /* UDP は全量が送信された場合だけ成功とし、短い送信は残りだけを別データグラムとして送らない。 */
                result = POTR_ERR_IO;
            }
            else
            {
                result = POTR_OK;
            }

            break;
        }

        if (send_rc == CPLAT_ERR_WOULD_BLOCK)
        {
            result = udp_wait_send_ready(ctx, watch, kind, &has_deadline, &deadline, detail);
            if (result == POTR_OK)
            {
                /* 待機成功は送信成功を意味しないため、必ず再送信して結果を判定する。 */
                continue;
            }
        }
        else
        {
            result = potr_internal_result_from_socket_result(send_rc, detail);
        }

        break;
    }

    return result;
}

/*
 * 送信の空きがなかった UDP ソケットで、絶対期限までの残り時間だけ送信可能を待つ。
 * 最初の呼び出しで、現在時刻から UDP 送信期限後を *deadline に設定し、以後は延長しない。
 * サービスを閉じる期限を過ぎた後は、FIN を除き、待たずに POTR_ERR_TIMEOUT を返す。相手の数だけ待ちが重なると、
 * 待つ間に保持するロックを閉じる処理が待ち、期限を大きく超えるためである。
 * 送り直してよい場合は POTR_OK を返す。期限の超過は POTR_ERR_TIMEOUT、単調時刻の取得の失敗は POTR_ERR_IO、
 * 待機の失敗と解除は待機の結果を変換した結果コードを返す。detail には待機の失敗の詳細を格納する。
 */
static int udp_wait_send_ready(potr_context *ctx, cplat_socket_watch *watch, udp_send_kind kind, int *has_deadline,
                               cplat_monotonic_time *deadline, cplat_error *detail)
{
    cplat_monotonic_time now;
    cplat_timespan timeout = {(int64_t)(POTR_UDP_SEND_TIMEOUT_MS / 1000U),
                              (int64_t)(POTR_UDP_SEND_TIMEOUT_MS % 1000U) * INT64_C(1000000)};
    cplat_timespan remaining;
    int order = 0;
    int wait_rc;

    cplat_error_clear(detail);

    if (kind == UDP_SEND_KIND_NORMAL && potr_internal_close_is_expired(ctx) != 0)
    {
        return POTR_ERR_TIMEOUT;
    }

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        return POTR_ERR_IO;
    }

    if (*has_deadline == 0)
    {
        if (cplat_monotonic_time_add_timespan(&now, &timeout, deadline) != CPLAT_OK)
        {
            return POTR_ERR_IO;
        }

        *has_deadline = 1;
    }

    if (cplat_monotonic_time_compare(&now, deadline, &order) != CPLAT_OK)
    {
        return POTR_ERR_IO;
    }

    if (order >= 0)
    {
        return POTR_ERR_TIMEOUT;
    }

    if (cplat_monotonic_time_difference(deadline, &now, &remaining) != CPLAT_OK)
    {
        return POTR_ERR_IO;
    }

    wait_rc = cplat_socket_watch_wait_writable(watch, ctx->recv_cancel, remaining, detail);
    if (wait_rc == CPLAT_OK)
    {
        return POTR_OK;
    }

    return potr_internal_result_from_socket_result(wait_rc, detail);
}
