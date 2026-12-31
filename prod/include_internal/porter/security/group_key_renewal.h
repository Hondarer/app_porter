/**
 *******************************************************************************
 *  @file           group_key_renewal.h
 *  @brief          証明書方式の一対多の送信者が、グループ鍵を替える処理を定義します。
 *
 *  送信者は、失効リストを読み直し、受信者の証明書を確かめ直して、合格した受信者にだけ次の鍵を配ります。\n
 *  全員の返信がそろうか、期限を過ぎると、次の鍵に替えます。配る間は、いまの鍵で送信を続けます。
 *******************************************************************************
 */
#ifndef POTR_SECURITY_GROUP_KEY_RENEWAL_H
#define POTR_SECURITY_GROUP_KEY_RENEWAL_H

#include <stdint.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>
#include <cplat/sync/sync.h>
#include <porter/porter_type.h>
#include <porter/security/certificate.h>

/** グループ鍵を替える処理の状態です。0 で初期化すると、動いていない状態になります。 */
typedef struct potr_internal_group_key_renewal
{
    cplat_thread *thread;             /**< 周期の処理、証明書の再検証、KEY の再送、期限の処理を行うスレッド。 */
    cplat_local_lock *mutex;          /**< requested、signaled、stopping を保護する末端のロック。 */
    cplat_condvar *wakeup;            /**< スレッドを起こす条件変数。 */
    int requested;                    /**< 利用側が、鍵を替えることを求めたか。mutex で保護。 */
    int signaled;                     /**< スレッドに、状態を見直すことを求めたか。mutex で保護。 */
    int stopping;                     /**< スレッドの終了を求めたか。mutex で保護。 */
    int pending;                      /**< 次の鍵を配る処理を、まだ始めていないか。スレッドだけが使用。 */
    int has_periodic;                 /**< 周期の処理を行うか。スレッドだけが使用。 */
    uint32_t round;                   /**< 証明書を確かめ直した回の番号。スレッドだけが使用。 */
    cplat_monotonic_time periodic_at; /**< 次の周期の時刻。スレッドだけが使用。 */
    cplat_monotonic_time deadline;    /**< 配布の期限。distributing が 1 の間だけ有効。certificate_mutex で保護。 */
    int distributing;                 /**< 次の鍵を配っているか。certificate_mutex で保護。 */
    int _pad;                         /**< 8 [byte] 境界のパディング。 */
} potr_internal_group_key_renewal;

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     *  @brief          グループ鍵を替えるスレッドを起動します。
     *  @param[in,out]  ctx サービス。NULL は不可です。
     *  @return         成功時と、証明書方式の一対多の送信者ではない場合は POTR_OK。
     *                  引数が NULL の場合は POTR_ERR_INVALID_ARGUMENT、単調時計の取得の失敗は POTR_ERR_IO、
     *                  同期資源とスレッドを生成できない場合は POTR_ERR_UNKNOWN。失敗時は途中の資源を解放します。
     *  @note           受信スレッドの起動前に呼びます。受信スレッドは、KEY_ACK を受け取るとこの資源を使います。
     */
    int potr_internal_group_key_renewal_start(potr_context *ctx);

    /**
     *  @brief          グループ鍵を替えるスレッドを終了します。
     *  @param[in,out]  ctx サービス。NULL と、起動していない場合は何もしません。
     *  @note           FIN の後に KEY を送らないよう、FIN を送る前に呼びます。
     *                  受信スレッドが使う同期資源は残し、potr_internal_group_key_renewal_dispose() で解放します。
     */
    void potr_internal_group_key_renewal_stop(potr_context *ctx);

    /**
     *  @brief          グループ鍵を替える処理の同期資源を解放します。
     *  @param[in,out]  ctx サービス。NULL は不可です。全スレッドの停止後に呼びます。
     */
    void potr_internal_group_key_renewal_dispose(potr_context *ctx);

    /**
     *  @brief          周期を待たずに、鍵を替えることを求めます。
     *  @param[in,out]  ctx サービス。NULL は不可です。スレッドの起動後に呼びます。
     *  @note           すぐに戻ります。配布中の場合は、鍵を替えた後にもう 1 回行います。
     */
    void potr_internal_group_key_renewal_request(potr_context *ctx);

    /**
     *  @brief          サービス全体の閉塞の間に見送った処理を、すぐに確かめ直させます。
     *  @param[in,out]  ctx サービス。NULL は不可です。鍵を替えるスレッドがないサービスでは何もしません。
     */
    void potr_internal_group_key_renewal_wake(potr_context *ctx);

    /**
     *  @brief          鍵を確立した受信者へ、いまの鍵の配布を始めます。
     *  @param[in,out]  ctx サービス。NULL は不可です。
     *  @param[in,out]  state 鍵を確立した受信者の状態。NULL は不可です。
     *  @param[in]      now 現在の単調時刻。
     *  @note           次の鍵の配布中は、いまの鍵の返信を受け取ってから、次の鍵を送ります。配布の期限は延ばしません。
     *                  呼び出し側が certificate_mutex と callback_mutex を保持します。
     */
    void potr_internal_group_key_renewal_add_receiver_locked(potr_context *ctx, potr_internal_certificate_state *state,
                                                             cplat_monotonic_time now);

    /**
     *  @brief          受信者がグループ鍵を受け取ったことを記録し、全員の返信がそろえば鍵を替えます。
     *  @param[in,out]  ctx サービス。NULL は不可です。
     *  @param[in,out]  state 返信した受信者の状態。NULL は不可です。
     *  @param[in]      number 受信者が受け取った鍵の番号。返信を待っている番号と違う場合は何もしません。
     *  @param[in]      now 現在の単調時刻。
     *  @note           呼び出し側が certificate_mutex と callback_mutex を保持します。
     */
    void potr_internal_group_key_renewal_acknowledge_locked(potr_context *ctx, potr_internal_certificate_state *state,
                                                            uint8_t number, cplat_monotonic_time now);

    /**
     *  @brief          受信者が鍵の確立をやり直すときに、確立の状態を消去します。
     *  @param[in,out]  ctx サービス。NULL は不可です。
     *  @param[in,out]  state やり直す受信者の状態。NULL は不可です。
     *  @param[in,out]  receiver state を持つ受信者。保持している送出上限を捨て、送信を待たせる相手から除きます。
     *                  受信者を管理しない通信種別では NULL を指定します。
     *  @param[in]      now 現在の単調時刻。
     *  @note           次の鍵の配布で返信を待っていた受信者は、確立し直すまでの間も、待つ相手に残します。
     *                  呼び出し側が certificate_mutex と callback_mutex を保持します。receiver を指定した場合は、
     *                  ロックを解放した後に potr_internal_send_queue_wake_flow() を呼びます。
     */
    void potr_internal_group_key_renewal_restart_receiver_locked(potr_context *ctx,
                                                                 potr_internal_certificate_state *state,
                                                                 potr_internal_receiver *receiver,
                                                                 cplat_monotonic_time now);

    /**
     *  @brief          返信のない KEY を送り直す間隔を返します。
     *  @param[in]      ctx サービス。NULL は不可です。
     *  @return         配布の期限の 10 分の 1。100 ミリ秒より短い場合は 100 ミリ秒。失敗モードのない純関数のため、共通結果コードの適用対象外。
     */
    cplat_timespan potr_internal_group_key_renewal_resend_interval(const potr_context *ctx);

#ifdef __cplusplus
}
#endif
#endif /* POTR_SECURITY_GROUP_KEY_RENEWAL_H */
