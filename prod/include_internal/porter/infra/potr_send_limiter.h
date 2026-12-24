/**
 *******************************************************************************
 *  @file           potr_send_limiter.h
 *  @brief          送信の速さの制限で使う、送ってよい量の管理を定義します。
 *  @author         Tetsuo Honda
 *  @date           2026/12/24
 *  @version        1.0.0
 *
 *  トークン バケットで、サービスが送ってよい量 (残量) を管理します。\n
 *  残量は、設定した速度で増え、集中許容量で止まり、ソケットへ渡した長さだけ減ります。\n
 *  次の順で使うと、任意の t 秒間に送る量が「速度 × t + 集中許容量」以下になります。
 *
 *  1. 送る前に potr_internal_send_limiter_check() で残量を確かめ、足りなければ待ちます。
 *  2. 送った後に potr_internal_send_limiter_consume() で、ソケットへ渡せた長さを差し引きます。
 *
 *  残量を待って使うスレッドは 1 つだけとします。\n
 *  待たずに送るパケット (制御パケット) は、ほかのスレッドから 2 だけを行います。
 *  残量は負になることがあり、その分は 1 の待ちが長くなることで埋め合わせます。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef POTR_SEND_LIMITER_H
#define POTR_SEND_LIMITER_H

#include <stddef.h>
#include <stdint.h>

#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>
#include <cplat/sync/sync.h>

/** 送信の速度の上限として受け付ける最大値 [bit/s] (1 Tbps)。 */
#define POTR_INTERNAL_SEND_RATE_MAX UINT64_C(1000000000000)

/**
 *  @brief  送ってよい量 (残量) の状態です。
 *
 *  量はビット単位で持ちます。速度がビット毎秒のため、増える量を割り算なしで求められるためです。\n
 *  updated_at、balance、fraction は mutex で保護します。それ以外は、初期化の後に変更しません。
 */
typedef struct potr_internal_send_limiter
{
    cplat_local_lock *mutex;         /**< 残量の排他制御。保持したまま、ほかのロックを取得しません。 */
    uint64_t rate;                   /**< 速度 [bit/s]。 */
    int64_t capacity;                /**< 残量の上限 [bit]。集中許容量の 8 倍です。 */
    int64_t balance;                 /**< 残量 [bit]。負になることがあります。 */
    uint64_t fraction;               /**< 残量の 1 ビット未満の端数 (10 億分の 1 ビット単位)。0 以上 10 億未満です。 */
    cplat_monotonic_time updated_at; /**< 残量を最後に増やした時刻。 */
} potr_internal_send_limiter;

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
     *  @brief          残量を満杯にして、管理を始めます。
     *  @param[out]     limiter     初期化する状態。
     *  @param[in]      rate        速度 [bit/s]。1 以上 POTR_INTERNAL_SEND_RATE_MAX 以下を指定します。
     *  @param[in]      burst_size  集中許容量 [byte]。1 以上を指定します。
     *  @retval         POTR_OK                     初期化しました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT   limiter が NULL、または値が範囲外です。
     *  @retval         POTR_ERR_IO                 単調時刻を取得できません。
     *  @retval         POTR_ERR_UNKNOWN            同期資源を生成できません。
     *
     *  失敗した場合は資源を残しません。potr_internal_send_limiter_dispose() を呼んでも構いません。
     */
    extern int potr_internal_send_limiter_init(potr_internal_send_limiter *limiter, uint64_t rate, uint32_t burst_size);

    /**
     *  @brief          管理を終え、資源を解放します。
     *  @param[in,out]  limiter     解放する状態。NULL と、ゼロで初期化した状態では何もしません。
     *  @note           使用するすべてのスレッドが終了した後に呼びます。
     */
    extern void potr_internal_send_limiter_dispose(potr_internal_send_limiter *limiter);

    /**
     *  @brief          指定した長さを、いま送ってよいかを確かめます。残量は減らしません。
     *  @param[in,out]  limiter         残量の状態。
     *  @param[in]      size            送る長さ [byte]。集中許容量以下を指定します。
     *  @param[out]     available_out   いま送ってよい長さ [byte]。残量が負の場合は 0 です。
     *  @param[out]     wait_out        size を送れるようになるまでの時間。いま送ってよい場合は 0 です。
     *  @retval         POTR_OK                     確かめました。送ってよいかは wait_out で判定します。
     *  @retval         POTR_ERR_INVALID_ARGUMENT   引数が NULL、または size が集中許容量を超えています。
     *  @retval         POTR_ERR_IO                 単調時刻を取得できません。残量は変わりません。
     *
     *  size が集中許容量を超える場合は、いくら待っても足りないため、待ち時間を返さずに失敗とします。\n
     *  失敗した場合は、出力先を変更しません。\n
     *  待つ間に、ほかのスレッドが残量を減らすことがあります。待った後に、もう一度確かめてください。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    extern int potr_internal_send_limiter_check(potr_internal_send_limiter *limiter, size_t size, size_t *available_out,
                                                cplat_timespan *wait_out);

    /**
     *  @brief          ソケットへ渡した長さを、残量から差し引きます。待ちません。
     *  @param[in,out]  limiter     残量の状態。
     *  @param[in]      size        ソケットへ渡せた長さ [byte]。残量を超えてもよく、残量は負になります。
     *  @retval         POTR_OK                     差し引きました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT   limiter が NULL です。
     *  @retval         POTR_ERR_IO                 単調時刻を取得できません。長さは差し引き済みです。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    extern int potr_internal_send_limiter_consume(potr_internal_send_limiter *limiter, size_t size);

#ifdef __cplusplus
}
#endif /* __cplusplus */

/**
 *  @brief          残量を持つか (送信の速さを制限するか) を返します。
 *  @param[in]      limiter     残量の状態。初期化していない場合と、破棄した後は、ゼロで初期化した状態とします。
 *  @return         持つ場合は 1、持たない場合は 0。失敗モードのない述語のため、共通結果コードの適用対象外です。
 *
 *  サービスの残量は、スレッドの起動前に作り、すべてのスレッドの終了後に破棄します。
 *  その間は結果が変わらないため、ロックを取得しません。
 */
static inline int potr_internal_send_limiter_is_enabled(const potr_internal_send_limiter *limiter)
{
    return limiter->mutex != NULL;
}

#endif /* POTR_SEND_LIMITER_H */
