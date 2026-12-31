/**
 *******************************************************************************
 *  @file           api_close_udp.h
 *  @brief          再送を行う UDP のサービスを閉じるときに、届いたことを確かめる内部関数を定義します。
 *  @author         Tetsuo Honda
 *  @date           2026/12/31
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef API_CLOSE_UDP_PRIVATE_H
#define API_CLOSE_UDP_PRIVATE_H

#include <porter/potr_context.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
     *  @brief          残りのデータを送り切り、相手が最後まで受け取ったことを確かめます。
     *
     *  すべて確かめた場合、待つ相手がいなくなった場合、サービスを閉じる期限を過ぎた場合に戻ります。\n
     *  期限を過ぎた場合は、送信キューを中断して残りを捨て、close_timed_out に記録します。\n
     *  サービスを閉塞している場合と、継続できない異常が起きている場合は、確認を行わずに戻ります。
     *
     *  @param[in,out]  ctx     再送を行う UDP で、DATA を送る側のコンテキスト。NULL は許可しません。
     *
     *  @pre            close_requested を設定し、サービスを閉じる期限を公開していること。
     *                  受信、送信、ヘルス チェックのスレッドが動いていること。
     *  @par            スレッド セーフ
     *  サービスを閉じるスレッドだけが、ロックを保持せずに呼び出します。
     */
    void api_confirm_udp_delivery(potr_context *ctx);

    /**
     *  @brief          サービスを閉じる関数の戻り値を決めます。POTR_OK 以外の場合は、警告を出力します。
     *  @param[in,out]  ctx     再送を行う UDP で、DATA を送る側のコンテキスト。NULL は許可しません。
     *  @retval         POTR_OK                 開いてから送ったデータがすべて届いたことを確かめました。
     *  @retval         POTR_ERR_TIMEOUT        確かめ終わる前に、サービスを閉じる期限を過ぎました。
     *  @retval         POTR_ERR_DISCONNECTED   届かなかったデータか、届いたことを確かめられないデータがあります。
     *
     *  @pre            受信と送信のスレッドが終了していること。それまでに処理したパケットは、すべて結果に反映されます。
     */
    int api_decide_udp_close_result(potr_context *ctx);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* API_CLOSE_UDP_PRIVATE_H */
