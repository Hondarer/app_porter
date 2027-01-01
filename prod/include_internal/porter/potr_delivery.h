/**
 *******************************************************************************
 *  @file           potr_delivery.h
 *  @brief          送ったデータが相手に届いたことを、UDP で数えるための状態と判定を定義します。
 *  @author         Tetsuo Honda
 *  @date           2026/12/31
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */
#ifndef POTR_DELIVERY_H
#define POTR_DELIVERY_H

#include <stdint.h>
#include <string.h>

#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>
#include <cplat/clock/utc_time.h>
#include <porter/infra/time.h>
#include <porter/porter_type.h>
#include <porter/protocol/packet.h>

/** 届かなかったデータがあると分かった理由です。 */
typedef enum potr_internal_undelivered_reason
{
    POTR_UNDELIVERED_REASON_PEER_GONE = 0, /**< 確かめる前に、相手がいなくなりました。 */
    POTR_UNDELIVERED_REASON_SKIPPED = 1,   /**< 相手が途中のデータを利用者へ渡せませんでした。 */
    POTR_UNDELIVERED_REASON_DROPPED = 2    /**< 送信が成功を返したデータを、送る前に捨てました。 */
} potr_internal_undelivered_reason;

/** 相手が範囲の通知で知らせた、受け取った番号です。 */
typedef struct potr_internal_receive_notice
{
    int64_t session_tv_sec;  /**< 相手のセッション開始 UTC 秒。 */
    int64_t session_tv_nsec; /**< 相手のセッション開始 UTC ナノ秒。 */
    uint32_t session_id;     /**< 相手のセッション識別子。 */
    uint32_t received_next;  /**< 相手が次に受け取る番号。 */
    uint32_t received_first; /**< 相手の受け取り始めの番号。 */
    int is_skipped;          /**< 相手が途中のデータを利用者へ渡せなかったことがあるか (1: ある)。 */
    int has_pending;         /**< 相手に処理待ちのデータがあるか (1: ある)。 */
    int _pad;                /**< パディング (構造体を 8 [byte] 境界に揃える)。 */
} potr_internal_receive_notice;

/**
 *  送信側が、相手ごとに持つ「届いたことを確かめた番号」です。
 *
 *  confirmed_seq の手前までは、切れ目なく届いたことを表します。\n
 *  1 対 1 の種別では、最初に送る番号から始め、相手が替わっても引き継ぎます。
 *  multicast と broadcast では、受信者が最初に知らせた、受け取り始めの番号から始めます。
 */
typedef struct potr_internal_delivery
{
    int64_t session_tv_sec; /**< 最後に番号を知らせた相手のセッション開始 UTC 秒。is_notified が 1 の間だけ有効。 */
    int64_t
        session_tv_nsec; /**< 最後に番号を知らせた相手のセッション開始 UTC ナノ秒。is_notified が 1 の間だけ有効。 */
    potr_internal_optional_monotonic_time notified_at; /**< 最後に範囲の通知を受けた時刻。未設定は未受信。 */
    potr_internal_optional_monotonic_time
        close_query_at;      /**< 閉じる処理が、最初に確認の問い合わせを送った時刻。未設定は未送信。 */
    uint32_t session_id;     /**< 最後に番号を知らせた相手のセッション識別子。is_notified が 1 の間だけ有効。 */
    uint32_t confirmed_seq;  /**< 確かめた番号。この番号の手前まで届いています。 */
    uint32_t received_first; /**< 相手が知らせた受け取り始めの番号。is_notified が 1 の間だけ有効。 */
    uint32_t
        hinted_seq;  /**< DATA に載った範囲から、この番号の手前まで届いたと分かる番号。has_hint が 1 の間だけ有効。 */
    int is_notified; /**< 相手から、受け取り始めの番号を知らされたか (1: 知らされた)。 */
    int is_skipped;  /**< 相手が途中のデータを利用者へ渡せなかったことを、すでに記録したか (1: 記録した)。 */
    int has_pending; /**< 最後の通知の時点で、相手に処理待ちのデータがあったか (1: あった)。is_notified が 1 の間だけ有効。 */
    int has_hint; /**< hinted_seq が有効か (1: 有効)。 */
    int is_peer_closed; /**< 相手の FIN を受けたか (1: 受けた)。1 対 1 の種別だけで使い、新しいセッションの採用で 0 に戻します。 */
    int _pad; /**< パディング (構造体を 8 [byte] 境界に揃える)。 */
} potr_internal_delivery;

/** 1 対 1 の種別で、送信中に届いたことを確かめる問い合わせの状態です。送信スレッドだけが更新します。 */
typedef struct potr_internal_delivery_probe
{
    potr_internal_optional_monotonic_time
        unconfirmed_since_at; /**< 確かめていない番号ができた時刻。未設定は、すべて確かめたことを表します。 */
    potr_internal_optional_monotonic_time
        first_query_at; /**< いまの確認で、最初に問い合わせを送った時刻。未設定は未送信。 */
    potr_internal_optional_monotonic_time
        last_query_at;         /**< いまの確認で、最後に問い合わせを送った時刻。未設定は未送信。 */
    uint32_t checked_next_seq; /**< 前に DATA を送った時点の、自局が次に使う番号。 */
    int is_stopped;            /**< 何も届かないため、問い合わせを止めているか (1: 止めている)。 */
} potr_internal_delivery_probe;

/**
 *  受信側が、受信の状態を作り直しても残す、受け取り始めの番号です。受信スレッドだけが読み書きします。
 *
 *  同じ送信者のセッションの続きを受け取ったのか、途中を飛ばしたのかを見分けるために使います。
 */
typedef struct potr_internal_receive_start
{
    cplat_utc_time session_ts; /**< 送信者のセッション開始時刻。 */
    uint32_t session_id;       /**< 送信者のセッション識別子。 */
    uint32_t received_first;   /**< 受け取り始めの番号。 */
    uint32_t received_next;    /**< 次に受け取る番号。受け取り直しても、前に知らせた番号より戻しません。 */
    uint32_t first_skipped;    /**< 最初に利用者へ渡せなかった番号。is_skipped が 1 の間だけ有効。 */
    int is_known;              /**< 送信者のセッションを採用したことがあるか (1: ある)。0 の間、ほかの値は無効です。 */
    int is_skipped;            /**< このセッションで途中のデータを利用者へ渡せなかったことがあるか (1: ある)。 */
    int is_first_element_checked; /**< 受け取り始めた後の最初の要素が、メッセージの先頭かどうかを調べたか (1: 調べた)。 */
    int _pad;                     /**< パディング (構造体を 8 [byte] 境界に揃える)。 */
} potr_internal_receive_start;

/**
 *  @brief          確かめた番号を、最初に送る番号から始めます。
 *  @param[out]     delivery    初期化する状態。
 *  @param[in]      first_seq   最初に送る番号。
 */
static inline void potr_internal_delivery_init(potr_internal_delivery *delivery, uint32_t first_seq)
{
    memset(delivery, 0, sizeof(*delivery));
    delivery->confirmed_seq = first_seq;
}

/**
 *  @brief          指定した番号が、相手に届いたと分かっているかを返します。
 *  @param[in]      delivery    確かめた番号の状態。
 *  @param[in]      seq_num     調べる番号。
 *  @return         届いたと分かっている場合は 1、分からない場合は 0。失敗モードのない述語のため共通結果コードの適用対象外。
 */
static inline int potr_internal_delivery_has_received(const potr_internal_delivery *delivery, uint32_t seq_num)
{
    return (int32_t)(seq_num - delivery->confirmed_seq) < 0 ||
           (delivery->has_hint != 0 && (int32_t)(seq_num - delivery->hinted_seq) < 0);
}

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
     *  @brief          フロー制御パケットから、相手が受け取った番号を取り出します。
     *  @param[in]      packet      形式の検査を終えたフロー制御パケット。NULL は許可しません。
     *  @param[in]      reasons     パケットの理由 (POTR_FLOW_CONTROL_REASON_*)。
     *  @return         受け取った番号。
     */
    extern potr_internal_receive_notice potr_internal_receive_notice_from_packet(const potr_packet *packet,
                                                                                 uint8_t reasons);

    /**
     *  @brief          1 対 1 の種別で、相手が知らせた番号を反映します。
     *
     *  相手か、受け取り始めの番号が前の通知と違い、受け取り始めの番号が確かめた番号より先の場合は、その間のデータが
     *  届いていません。調べた後に、確かめた番号を、次に受け取る番号まで進めます。\n
     *  次に受け取る番号が、確かめた番号より前の場合と、next_seq より先の場合は、番号を反映しません。\n
     *  「途中のデータを利用者へ渡せなかった」印が、同じ相手から初めて付いた場合も、届いていないデータがあります。
     *
     *  @param[in,out]  delivery    確かめた番号の状態。
     *  @param[in]      notice      相手が知らせた番号。
     *  @param[in]      next_seq    自局が次に使う番号。
     *  @param[in]      now         通知を受けた時刻。
     *  @param[out]     reason_out  届いていないデータがある場合の理由の格納先。
     *  @return         届いていないデータがある場合は 1、ない場合は 0。
     *                  失敗モードのない更新のため共通結果コードの適用対象外。
     */
    extern int potr_internal_delivery_accept_single(potr_internal_delivery *delivery,
                                                    const potr_internal_receive_notice *notice, uint32_t next_seq,
                                                    cplat_monotonic_time now,
                                                    potr_internal_undelivered_reason *reason_out);

    /**
     *  @brief          multicast と broadcast で、受信者が知らせた番号を反映します。
     *
     *  「途中のデータを利用者へ渡せなかった」印が初めて付いた場合は、届いていないデータがあります。印は、番号の新旧によらず調べます。
     *
     *  @param[in,out]  delivery    受信者ごとの、確かめた番号の状態。
     *  @param[in]      notice      受信者が知らせた番号。
     *  @param[in]      next_seq    自局が次に使う番号。
     *  @param[in]      now         通知を受けた時刻。
     *  @return         届いていないデータがある場合は 1、ない場合は 0。
     *                  失敗モードのない更新のため共通結果コードの適用対象外。
     */
    extern int potr_internal_delivery_accept_shared(potr_internal_delivery *delivery,
                                                    const potr_internal_receive_notice *notice, uint32_t next_seq,
                                                    cplat_monotonic_time now);

    /**
     *  @brief          相手の FIN に載った番号で、確かめた番号を進めます。
     *
     *  番号は、受け取り始めの番号を知らされている相手のセッションの FIN だけを使います。\n
     *  相手が閉じたことは、番号を使わない場合も記録します。閉じる処理が、待つのをやめる判定に使います。
     *
     *  @param[in,out]  delivery        確かめた番号の状態。
     *  @param[in]      packet          双方向の種別の FIN。NULL は許可しません。
     *  @param[in]      next_seq        自局が次に使う番号。
     */
    extern void potr_internal_delivery_accept_fin(potr_internal_delivery *delivery, const potr_packet *packet,
                                                  uint32_t next_seq);

    /**
     *  @brief          DATA に載った範囲の終わりから、届いたと分かる番号を記録します。
     *
     *  範囲は「次に受け取る番号 + window_size − 1」を超えないため、範囲の終わりから window_size − 1 を引いた番号の
     *  手前までは届いています。再送できない番号を、届いたと分かるかの判定にだけ使います。
     *
     *  @param[in,out]  delivery        確かめた番号の状態。
     *  @param[in]      send_limit      DATA に載った範囲の終わり。
     *  @param[in]      window_size     自局の window_size。
     *  @param[in]      next_seq        自局が次に使う番号。
     */
    extern void potr_internal_delivery_accept_limit(potr_internal_delivery *delivery, uint32_t send_limit,
                                                    uint32_t window_size, uint32_t next_seq);

    /**
     *  @brief          閉じる処理へ、相手からパケットが届いたことを知らせます。
     *
     *  閉じる処理が始まっていない場合は、何もしません。
     *
     *  @param[in,out]  ctx     コンテキスト。NULL は許可しません。
     *
     *  @par            スレッド セーフ
     *  受信スレッドから呼びます。delivery_mutex を取得します。
     */
    extern void potr_internal_delivery_notify(potr_context *ctx);

    /**
     *  @brief          届かなかったデータがあることを記録します。
     *
     *  記録は、サービスを閉じるまで消しません。閉じる処理が、戻り値を決めるために読みます。
     *
     *  @param[in,out]  ctx     コンテキスト。NULL は許可しません。
     *
     *  @par            スレッド セーフ
     *  任意のスレッドから呼べます。ロックを取得しません。
     */
    extern void potr_internal_mark_undelivered(potr_context *ctx);

    /**
     *  @brief          届かなかったデータがあることを記録し、警告を出力します。
     *  @param[in,out]  ctx             コンテキスト。NULL は許可しません。
     *  @param[in]      peer_id         警告に出力する相手の識別子。N 対 1 ではピア識別子、multicast と broadcast では
     *                                  受信者のセッション識別子、ほかの種別では POTR_PEER_NA。
     *  @param[in]      reason          理由。
     *  @param[in]      confirmed_seq   確かめた番号。
     *  @param[in]      next_seq        自局が次に使う番号。
     *
     *  @par            スレッド セーフ
     *  任意のスレッドから呼べます。ロックを取得しません。
     */
    extern void potr_internal_report_undelivered(potr_context *ctx, potr_peer_id peer_id,
                                                 potr_internal_undelivered_reason reason, uint32_t confirmed_seq,
                                                 uint32_t next_seq);

    /**
     *  @brief          採用したセッションの受け取り始めの番号と、「途中のデータを利用者へ渡せなかった」印を決めます。
     *
     *  同じセッションを続きから受け取る場合は、受け取り始めの番号を変えません。変えると、失われたデータがないのに、
     *  送信側が、途中を飛ばしたと判断するためです。
     *  次に受け取るはずだった番号より先から受け取る場合は、新しい番号に変え、印を付けます。
     *  番号の通知は失われることがあるため、途中を飛ばしたことを、印でも送信側へ知らせます。
     *  印は、送信者のセッションが替わるまで消しません。
     *
     *  @param[in,out]  start       残している番号。
     *  @param[in]      session_id  採用したセッションの識別子。
     *  @param[in]      session_ts  採用したセッションの開始時刻。NULL は許可しません。
     *  @param[in]      first_seq   受信ウィンドウを始める番号。
     */
    extern void potr_internal_receive_start_adopt(potr_internal_receive_start *start, uint32_t session_id,
                                                  const cplat_utc_time *session_ts, uint32_t first_seq);

    /**
     *  @brief          次に受け取る番号を進めます。前の番号より戻る場合は、何もしません。
     *  @param[in,out]  start       残している番号。
     *  @param[in]      next_seq    受信ウィンドウで次に受け取る番号。
     */
    extern void potr_internal_receive_start_advance(potr_internal_receive_start *start, uint32_t next_seq);

    /**
     *  @brief          受け取った番号のデータを、利用者へ渡せずに捨てたことを記録します。
     *
     *  「途中のデータを利用者へ渡せなかった」印を付けます。最初に捨てた番号だけを残します。
     *
     *  @param[in,out]  start       残している番号。
     *  @param[in]      lost_seq    捨てたデータの番号。分割したメッセージでは、先頭の断片が載っていた DATA の番号。
     *  @return         初めて印を付けた場合は 1、すでに付いている場合とセッションを採用していない場合は 0。
     *                  失敗モードのない更新のため共通結果コードの適用対象外。
     */
    extern int potr_internal_receive_start_mark_lost(potr_internal_receive_start *start, uint32_t lost_seq);

    /**
     *  @brief          FIN に載せる、次に受け取る番号を返します。
     *  @param[in]      start       残している番号。
     *  @return         切れ目なく受け取った最後の番号の次。途中のデータを利用者へ渡せなかったことがある場合は、最初に渡せなかった番号。
     *                  何も受け取っていない場合は 0。値を返すだけのため共通結果コードの適用対象外。
     */
    extern uint32_t potr_internal_receive_start_fin_seq(const potr_internal_receive_start *start);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_DELIVERY_H */
