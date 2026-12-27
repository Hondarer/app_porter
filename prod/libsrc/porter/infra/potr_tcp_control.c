/**
 *******************************************************************************
 *  @file           potr_tcp_control.c
 *  @brief          TCP 制御パケットの送信ヘルパーを提供します。
 *  @author         Tetsuo Honda
 *  @date           2026/07/07
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <string.h>
#include <cplat/base/platform.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>

#include <cplat/net/byteorder.h>
#include <cplat/net/socket.h>
#include <porter/infra/potr_result.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/infra/potr_tcp_control.h>
#include <porter/potr_context.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/trace/trace_point.h>

/* Doxygen コメントは、宣言に記載 */

int potr_internal_tcp_send_control_packet(potr_context *ctx, const potr_packet *pkt)
{
    uint8_t wire_buf[POTR_PACKET_HEADER_SIZE + POTR_CRYPTO_TAG_SIZE];
    size_t wire_size;
    int attempted = 0;
    int sent_any = 0;
    int last_err = POTR_ERR_IO;
    int i;

    if (ctx == NULL || pkt == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    /* すべての有効な TCP パスに対して制御パケットの送信を試行する。 */
    for (i = 0; i < ctx->n_path; i++)
    {
        if (ctx->tcp_conn_fd[i] == CPLAT_INVALID_SOCKET)
        {
            continue;
        }

        attempted = 1;

        cplat_local_lock_lock(ctx->tcp_send_mutex[i], cplat_timespan_infinity());
        wire_size = sizeof(wire_buf);
        int ret = potr_internal_packet_seal_for_context(ctx, &ctx->tx_session, pkt, wire_buf, &wire_size);
        if (ret == POTR_OK)
        {
            int send_ret = potr_internal_tcp_send_all_locked(ctx, i, wire_buf, wire_size, NULL, NULL);

            potr_internal_trace_point_send(ctx, i, pkt, wire_buf, wire_size, NULL, send_ret, 0);

            if (send_ret == POTR_OK)
            {
                sent_any = 1;
            }
            else if (send_ret == POTR_ERR_TIMEOUT)
            {
                last_err = POTR_ERR_TIMEOUT;
            }
            else if (last_err != POTR_ERR_TIMEOUT)
            {
                last_err = send_ret;
            }
        }

        cplat_local_lock_unlock(ctx->tcp_send_mutex[i]);

        if (ret != POTR_OK)
        {
            /*
             * 証明書方式では、先のパスで送った制御パケットに応じて相手がすべての接続を閉じると、鍵を破棄するため、
             * 残りのパスの暗号化に失敗する。1 本でも送れていれば、相手には届くため、成功とする。
             */
            return (sent_any != 0) ? POTR_OK : ret;
        }
    }

    /* 1 本以上のパスで送信成功した場合は POTR_OK、有効なパスがなければ切断、全パス失敗なら失敗理由を返す。 */
    if (sent_any)
    {
        return POTR_OK;
    }

    if (!attempted)
    {
        return POTR_ERR_DISCONNECTED;
    }

    return last_err;
}
