/**
 *******************************************************************************
 *  @file           receiver_report.h
 *  @brief          受信報告と返送元ごとのリプレイ記録を定義します。
 *
 *******************************************************************************
 */
#ifndef POTR_PROTOCOL_RECEIVER_REPORT_H
#define POTR_PROTOCOL_RECEIVER_REPORT_H
#include <stddef.h>
#include <stdint.h>
#include <cplat/clock/monotonic_time.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/protocol/window.h>
#include <porter/porter_const.h>
#include <porter/potr_delivery.h>
#include <porter/potr_flow_control.h>
#include <porter/security/certificate.h>

/**
 *  @brief          開封済みの受信報告の形式が正しいかを返します。
 *  @param[in]      packet  開封済みの受信報告 (payload_size はホスト バイト オーダー)。NULL は許可しません。
 *  @return         ペイロード長と経路ごとの状態の値が正しく、許可数の上限 (seq_num) が 0 の場合に
 *                  送出上限 (ack_num) も 0 であれば 1、それ以外は 0。
 *                  失敗モードのない述語のため共通結果コードの適用対象外。
 */
static inline int receiver_report_is_well_formed(const potr_packet *packet)
{
    size_t i;

    if (packet->payload == NULL || packet->payload_size != POTR_MAX_PATH ||
        (packet->seq_num == 0U && packet->ack_num != 0U))
    {
        return 0;
    }

    for (i = 0U; i < POTR_MAX_PATH; i++)
    {
        if (packet->payload[i] != POTR_PING_STATE_UNDEFINED && packet->payload[i] != POTR_PING_STATE_NORMAL &&
            packet->payload[i] != POTR_PING_STATE_ABNORMAL)
        {
            return 0;
        }
    }

    return 1;
}

/** 片方向 UDP の返送元セッション。離脱後も再利用までリプレイ記録を保持します。 */
typedef struct potr_internal_receiver
{
    potr_internal_certificate_state certificate; /**< 認証前から受信者ごとに保持する相互認証。 */
    potr_internal_replay_window replay_window;   /**< NACK と REPORT に共通の受信記録。 */
    struct potr_internal_receiver *next;         /**< 次の管理エントリ。 */
    cplat_monotonic_time last_report_at;         /**< 最後に受理した REPORT の到着時刻。 */
    cplat_monotonic_time retired_at;             /**< 離脱時刻。NACK だけのエントリは登録時刻。再利用順の基準。 */
    potr_internal_optional_monotonic_time flow_request_expires_at; /**< 受理した抑制の要求の期限。未設定は要求なし。 */
    uint64_t
        flow_send_limit; /**< 受理した送出上限の状態と通番の組 (POTR_FLOW_SEND_LIMIT_*)。multicast と broadcast では 0 = 上限の記録なしで、除外している受信者についても更新し続けます。 */
    potr_internal_optional_monotonic_time
        flow_first_limit_at; /**< 未通知または相手なしから最初に送出上限を受理した時刻。後続通知では更新しない。未設定は未受理。 */
    cplat_monotonic_time flow_limit_received_at; /**< 最後にフロー制御パケットを受理した時刻。 */
    cplat_monotonic_time flow_last_packet_at; /**< 最後に何らかのパケット (REPORT、NACK、フロー制御) を受理した時刻。 */
    potr_internal_optional_monotonic_time
        flow_limit_stalled_at; /**< 送出が送出上限に達して止まった時刻。未設定は停止なし。 */
    cplat_timespan
        flow_stall_accum; /**< multicast と broadcast で、この受信者が止める状態で送信者が送出を止めていた時間の積算。 */
    cplat_monotonic_time
        flow_unexclude_since_at; /**< 除外を解く条件を満たし始めた時刻。flow_unexclude_pending が 1 の間だけ有効。 */
    potr_internal_delivery
        delivery; /**< multicast と broadcast で、この受信者に届いたことを確かめた番号。callback_mutex で保護。 */
    potr_internal_response_record reject_record; /**< この受信者へ最後に REJECT を返した記録。callback_mutex で保護。 */
    int64_t session_tv_sec;                      /**< 受信者のセッション開始 UTC 秒。 */
    int64_t session_tv_nsec;                     /**< 受信者のセッション開始 UTC ナノ秒部。 */
    uint32_t session_id;                         /**< 受信者のセッション識別子。 */
    uint8_t path_state[POTR_MAX_PATH];           /**< 受信者が報告した経路受信状態。 */
    int active;                                  /**< 期限内に REPORT を受信したエントリ。 */
    int flow_excluded; /**< multicast と broadcast で、送信を待たせる対象から除外しているか (1: 除外中)。 */
    int flow_silent; /**< 送出上限に達した後、何も届かずに有効期限が経過し、送出上限を破棄したか (1: 破棄した)。何か届くと 0 に戻します。 */
    potr_internal_flow_stall_kind
        flow_last_stall; /**< 前回の判定時点の状態 (止める状態か、積算を据え置くか)。除外中も活動中なら記録します。callback_mutex で保護。 */
    int flow_last_other_idle; /**< 前回の判定時点で、ほかの受信者の 1 台以上が手待ちだったか (1: 手待ちだった)。multicast と broadcast だけで使います。callback_mutex で保護。 */
    int flow_unexclude_pending; /**< 除外を解く条件を満たし始めた時刻を記録中か (1: 記録中)。 */
    uint8_t
        flow_request_reasons; /**< 最後に受理した抑制の要求の理由 (POTR_FLOW_CONTROL_REASON_*)。要求なしでは 0。callback_mutex で保護。 */
    uint8_t _pad[3];        /**< パディング (payload_limit を 4 [byte] 境界に揃える)。 */
    uint32_t payload_limit; /**< この受信者が知らせた「自局の上限」[byte]。0 は不明。callback_mutex で保護。 */
    int _pad_payload_limit; /**< パディング (構造体を 8 [byte] 境界に揃える)。 */
} potr_internal_receiver;

/** 片方向 UDP の送信者が、再送の要求 (NACK) に応えるために調べる、求めた受信者の状態です。 */
typedef struct potr_internal_requester_state
{
    potr_internal_response_record reject_record; /**< この受信者へ最後に REJECT を返した記録。 */
    potr_internal_delivery delivery;             /**< この受信者に届いたことを確かめた番号。 */
    int is_excluded;                             /**< 送信を待たせる対象から除外しているか (1: 除外中)。 */
    int _pad;                                    /**< パディング (構造体を 8 [byte] 境界に揃える)。 */
} potr_internal_requester_state;

/** サービスを閉じるときに確かめる、multicast と broadcast の受信者の数です。 */
typedef struct potr_internal_receiver_close_status
{
    size_t found;       /**< 確かめる受信者の数。受信報告または範囲の通知を受け、監視の期限の内にある受信者です。 */
    size_t unconfirmed; /**< 最後まで届いたことを確かめていない受信者の数。除外している受信者を含みます。 */
    size_t waiting;     /**< 確認を待つ受信者の数。除外している受信者と、何も届かない受信者を含みません。 */
} potr_internal_receiver_close_status;

/** 除外を解く条件 (送出上限が次の通番より先にある状態) を維持する時間の倍率 (猶予時間の 10 倍)。 */
#define POTR_FLOW_UNEXCLUDE_GRACE_MULTIPLIER 10U

static_assert(POTR_FLOW_UNEXCLUDE_GRACE_MULTIPLIER == 10U, "porter: POTR_FLOW_UNEXCLUDE_GRACE_MULTIPLIER must be 10");

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
 *  @brief          認証後の REPORT、NACK またはフロー制御パケットを返送元ごとの記録で検査します。
 *
 *  フロー制御パケットを受理した場合は、返送元の抑制の要求の期限と理由を更新します。
 *  抑制の要求では「到着時刻 + 有効期限」とパケットの理由とし、解除では要求なしへ戻します。
 *  どちらも、返送元の送出上限を上書きし、受理した時刻を記録します。ただし、送出上限を運ばない印
 *  (POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT) が立っている場合は変えません。
 *  送出上限とともに届いた、次に受け取る番号と受け取り始めの番号で、届いたことを確かめた番号を進めます。
 *  届いていないデータがあると分かった場合は、未達を記録します (potr_internal_report_undelivered())。\n
 *  受信報告では、seq_num を許可数の上限として扱い、seq_num が 0 でない場合に ack_num を送出上限として扱います。
 *  送出上限を保持していない受信者の最初の通知として保持し、保持している送出上限がある場合は、
 *  より先へ進んでいる場合だけ更新します。\n
 *  multicast と broadcast では、除外している受信者の送出上限も更新し続け、除外を解く判定に使います。\n
 *  unicast で新しい受信者の項目を作る時点で、ハンドル側が未通知だった場合はハンドル側の基準通番を引き継ぎます。\n
 *  フロー制御パケットで、形式と理由の組み合わせが不正なもの (flow_control_is_well_formed()) は POTR_ERR_PROTOCOL とします。
 *  受信報告で、seq_num が 0 なのに ack_num が 0 でない場合も POTR_ERR_PROTOCOL とします。
 *  @param[in,out]  ctx 送信者。NULL は許可しません。
 *  @param[in]      packet 開封済みパケット。NULL は許可しません。
 *  @param[in]      wire_header 受信ヘッダー。NULL は許可しません。
 *  @return         受理時 POTR_OK、上限時 POTR_ERR_FULL、形式・リプレイ不正時 POTR_ERR_PROTOCOL、
 *                  確保失敗時 POTR_ERR_OUT_OF_MEMORY、時計取得失敗時 POTR_ERR_IO、NULL 時 POTR_ERR_INVALID_ARGUMENT。
 *  @note           send_window_mutex を取得して次に割り当てる通番を読んだ後、重ねずに callback_mutex を取得します。
 *                  所有権は移動しません。
 */
    int potr_internal_receiver_accept(potr_context *ctx, const potr_packet *packet, const uint8_t *wire_header);

    /**
 *  @brief          期限切れを除いた全受信者に届くグループの集合を返します。
 *
 *  最後の受信報告から health_timeout が経過した受信者を、活動中から外します。multicast と broadcast では、範囲の通知だけが届き、
 *  受信報告がまだ届いていない受信者も、最後にパケットが届いてから health_timeout が経過した時点で外します。
 *  外した受信者は、送信を待たせる対象と、サービスを閉じるときに確かめる対象になりません。
 *  @param[in,out]  ctx 送信者。NULL は許可しません。
 *  @param[in]      now 単調増加時刻。
 *  @return         ビット 0 がグループ 1 を表すマスク。報告中の受信者がなければ 0。
 *  @note           NULL は 0 を返します。集合を返す値関数のため結果コードの対象外です。
 *                  呼び出し側が callback_mutex を保持します。所有権は移動しません。
 */
    uint8_t potr_internal_receiver_groups_locked(potr_context *ctx, cplat_monotonic_time now);

    /**
 *  @brief          指定した単調増加時刻で有効な受信者に共通する正常経路グループの集合を返します。
 *  @param[in,out]  ctx 送信者。NULL は許可しません。
 *  @param[in]      now 判定に使う単調増加時刻。
 *  @return         ビット 0 がグループ 1 を表すマスク。報告中の受信者がなければ 0。
 *  @note           NULL は 0 を返します。集合を返す値関数のため結果コードの対象外です。
 *                  呼び出し側が callback_mutex を保持します。所有権は移動しません。
 */
    uint8_t potr_internal_receiver_groups_at_locked(potr_context *ctx, cplat_monotonic_time now);

    /**
     *  @brief          受信者を活動中から外し、送信を待たせる相手から除きます。
     *
     *  認証の状態を破棄した受信者と、鍵の確立をやり直す受信者に使います。以後の受信報告とフロー制御パケットを受け付けられず、
     *  保持している送出上限と抑制の要求が更新されないため、期限を待たずに破棄します。残すと、確立し直せなかった場合に、
     *  残りの受信者への送信も止まります。\n
     *  受信者の項目は残します。受信者が鍵を確立し直し、送出上限を知らせた時点で、再び送信を待たせる相手になります。
     *
     *  @param[in,out]  ctx         送信者。NULL は許可しません。
     *  @param[in,out]  receiver    ctx の管理表にある受信者。NULL は許可しません。
     *  @param[in]      now         単調増加時刻。
     *  @note           呼び出し側が callback_mutex を保持します。所有権は移動しません。
     *                  待っている送信スレッドに判定し直させるため、呼び出し側は、ロックを解放した後に
     *                  potr_internal_send_queue_wake_flow() を呼びます。
     */
    void potr_internal_receiver_retire_locked(potr_context *ctx, potr_internal_receiver *receiver,
                                              cplat_monotonic_time now);

    /**
 *  @brief          片方向 UDP の送信者が、受信者からの抑制の要求と送出上限によって送出を止めるべきかを判定します。
 *
 *  受信者が「止める状態」であるとは、有効な (期限内の) 要求があるか、受理した送出上限に達している
 *  (next_seq が送出上限以上である) ことです。通番は循環を考慮した差で比較します。\n
 *  unicast では、「止める状態」の受信者が 1 台でもあれば抑制します。\n
 *  multicast と broadcast では、除外していない受信者のうち 1 台でも「止める状態」であれば抑制します。
 *  受信者ごとに、その受信者が止める状態で送信者が送出を止めていて、待つ対象のほかの受信者の 1 台以上が
 *  手待ちである時間を積算し、それ以外の間は経過時間だけ減算します (0 を下回らない)。経過区間には前回の
 *  判定時点の状態を使います。手待ちとは、送ったデータをすべて受け取り、処理待ちのデータがなく、有効な
 *  要求もない状態です。ほかの受信者も受け取りか処理の途中なら、その受信者だけのために止まっているとは
 *  言えないためです。\n
 *  前回の止める状態の数 (活動中の除外受信者を含む) が除外上限を超える区間は、全員の積算を経過時間だけ減算します。
 *  有効な要求の理由が通信記録だけの受信者は、送出を止める判定には使いますが、送出上限に達していても積算を据え置き、
 *  この数に含めず、除外もしません (flow_stall_classify())。
 *  全体が遅い間は新しく除外せず、積算に基づく待機上限も適用しません。積算が猶予時間 (grace_ms) に達した受信者は、除外している数が
 *  flow_excluded_limit() の上限に達していない場合に除外します。
 *  除外した受信者は、その受信者の送出上限が next_seq より先にある状態が猶予時間の 10 倍の間続いた時点で
 *  除外を解き、積算を 0 に戻します。活動中でなくなった除外受信者も、除外、積算、解除用の計時を戻します。\n
 *  送出上限に達した時点から有効期限が経過しても、相手から何らかのパケット (フロー制御パケット、受信報告、NACK) が
 *  届いている間は破棄しません。何も届かずに有効期限が経過した受信者は、送出上限を破棄し、
 *  上限がないものとして扱います (unicast では相手なしへ遷移します)。
 *
 *  @param[in,out]  ctx 送信者。NULL は許可しません。
 *  @param[in]      now 単調増加時刻。
 *  @param[in]      next_seq 次に割り当てる DATA の通番。
 *  @param[out]     tracked 有効な要求、送出上限、0 でない積算、または除外が残っている受信者数の格納先。NULL は許可しません。
 *                  0 以外の間は、送出のたびに判定し直す必要があります。
 *  @param[out]     until_out 「止める状態」の受信者の判定が変わりうる最も早い単調増加時刻の格納先
 *                  (要求の期限、送出上限の破棄の時刻、または積算が猶予時間に達しうる時刻)。該当がなければ未設定。NULL は許可しません。
 *                  呼び出し元はこの時刻に判定し直します。
 *  @param[out]     allowance_out 抑制しない場合に、送信を待たせる対象の全員の送出上限に達するまでに送出できる
 *                  DATA のパケット数の格納先。送出上限を保持している受信者がなければ UINT32_MAX。NULL は許可しません。
 *                  全員の残りの最小値とします。1 台でも残りを超えて送ると、その受信者の受信ウィンドウに収まらない DATA が届き、
 *                  送信ウィンドウからも外れて再送できなくなるためです。
 *  @return         抑制する場合は 1、しない場合と引数が NULL の場合は 0。失敗モードのない述語のため結果コードの対象外です。
 *  @note           callback_mutex を内部で取得します。所有権は移動しません。
 */
    int potr_internal_receiver_flow_suppressed(potr_context *ctx, cplat_monotonic_time now, uint32_t next_seq,
                                               size_t *tracked, potr_internal_optional_monotonic_time *until_out,
                                               uint32_t *allowance_out);

    /**
     *  @brief          multicast と broadcast の送信者が、問い合わせに載せる受信者を返します。
     *
     *  除外していない受信者を、次の順に選びます。\n
     *  1. 送出上限に達している受信者を、送出上限が手前のものから順に。\n
     *  2. 手待ち (potr_internal_receiver_flow_suppressed()) か分からない活動中の受信者を、知らせた番号が先にあるものから順に。
     *     番号を知らせていない受信者は最後です。有効な要求がある受信者は、手待ちでないと分かるため含めません。\n
     *  1 の受信者が多い場合も、capacity が 2 以上なら、2 の受信者のために 1 個分を空けます。
     *
     *  @param[in,out]  ctx         送信者。NULL は許可しません。
     *  @param[in]      now         単調増加時刻。
     *  @param[in]      next_seq    次に割り当てる DATA の通番。
     *  @param[out]     list        受信者のセッション識別子の格納先 (service_id は設定しません)。NULL は許可しません。
     *  @param[in]      capacity    list に格納できる数。POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX を超える分は使いません。
     *  @return         格納した数。該当する受信者がない場合と、引数が NULL の場合は 0。
     *                  数を返す値関数のため結果コードの対象外です。
     *  @note           callback_mutex を内部で取得します。所有権は移動しません。
     */
    size_t potr_internal_receiver_query_list(potr_context *ctx, cplat_monotonic_time now, uint32_t next_seq,
                                             potr_internal_packet_session_hdr *list, size_t capacity);

    /**
     *  @brief          再送を求めた受信者の状態を返します。
     *  @param[in,out]  ctx         送信者。NULL は許可しません。
     *  @param[in]      requester   再送を求めた受信者の識別子。NULL は許可しません。
     *  @param[out]     state_out   状態の格納先。受信者が見つからない場合は 0 で初期化します。ただし unicast の delivery には、
     *                              受信者が見つからない場合も、サービスで確かめた番号を格納します。NULL は許可しません。
     *  @return         受信者が見つかった場合は 1、見つからない場合は 0。
     *                  失敗モードのない検索のため結果コードの対象外です。
     *  @note           callback_mutex を内部で取得します。所有権は移動しません。
     */
    int potr_internal_receiver_requester_state(potr_context *ctx, const potr_internal_packet_session_hdr *requester,
                                               potr_internal_requester_state *state_out);

    /**
     *  @brief          受信者へ REJECT を返した通番、送出番号、時刻を記録します。
     *  @param[in,out]  ctx         送信者。NULL は許可しません。
     *  @param[in]      requester   再送を求めた受信者の識別子。見つからない場合は何もしません。NULL は許可しません。
     *  @param[in]      seq_num     REJECT で返した通番。
     *  @param[in]      sent        REJECT の送出番号と経路の数。
     *  @param[in]      sent_at     REJECT を送った時刻。
     *  @note           callback_mutex を内部で取得します。所有権は移動しません。
     */
    void potr_internal_receiver_record_reject(potr_context *ctx, const potr_internal_packet_session_hdr *requester,
                                              uint32_t seq_num, potr_internal_nack_sent sent,
                                              cplat_monotonic_time sent_at);

    /**
     *  @brief          サービスを閉じるときに、最後まで届いたことを確かめていない受信者を返します。
     *
     *  除外している受信者も含みます。返した受信者には、確認の問い合わせを最初に送った時刻として now を記録します。
     *
     *  @param[in,out]  ctx         送信者。NULL は許可しません。
     *  @param[in]      now         単調増加時刻。
     *  @param[in]      next_seq    次に割り当てる DATA の通番。
     *  @param[in,out]  position    確認済みを含む管理表の走査位置。初回は 0。次に調べる位置を返します。NULL は許可しません。
     *  @param[out]     list        受信者のセッション識別子の格納先 (service_id は設定しません)。NULL は許可しません。
     *  @param[in]      capacity    list に格納できる数。
     *  @return         格納した数。数を返す値関数のため結果コードの対象外です。
     *  @note           callback_mutex を内部で取得します。所有権は移動しません。
     */
    size_t potr_internal_receiver_unconfirmed_list(potr_context *ctx, cplat_monotonic_time now, uint32_t next_seq,
                                                   size_t *position, potr_internal_packet_session_hdr *list,
                                                   size_t capacity);

    /**
     *  @brief          サービスを閉じるときに確かめる受信者の数を返します。
     *
     *  確認の問い合わせを最初に送った時刻と、最後にパケットを受けた時刻の遅いほうから request_lifetime が経過した受信者と、
     *  何も届かずに送出上限を破棄した受信者は、確認を待つ数に含めません。
     *
     *  @param[in,out]  ctx         送信者。NULL は許可しません。
     *  @param[in]      now         単調増加時刻。
     *  @param[in]      next_seq    次に割り当てる DATA の通番。
     *  @param[out]     until_out   待つ受信者のうち、最も早く待つのをやめる時刻の格納先。待つ受信者がなければ未設定。NULL は許可しません。
     *  @return         受信者の数。
     *  @note           callback_mutex を内部で取得します。所有権は移動しません。
     */
    potr_internal_receiver_close_status
    potr_internal_receiver_get_close_status(potr_context *ctx, cplat_monotonic_time now, uint32_t next_seq,
                                            potr_internal_optional_monotonic_time *until_out);

    /**
     *  @brief          片方向の unicast で、いまの受信者が、何も届かないためにいなくなったと判断済みかを返します。
     *
     *  最後にパケットが届いた受信者を、いまの受信者とみなします。サービスごとの送出上限は、受信者を認識した時点で
     *  使わなくなるため、いなくなったかどうかは、この関数で調べます。
     *
     *  @param[in,out]  ctx         送信者。NULL は許可しません。
     *  @return         一度は範囲を知らせた受信者が、送出上限に達した後、何も届かずに有効期限を過ぎた場合は 1、それ以外は 0。
     *                  受信者がいない場合と、一度も範囲を知らせていない場合は 0。
     *                  失敗モードのない述語のため結果コードの対象外です。
     *  @note           callback_mutex を内部で取得します。所有権は移動しません。
     */
    int potr_internal_receiver_is_silent(potr_context *ctx);
#ifdef __cplusplus
}
#endif /* __cplusplus */
#endif /* POTR_PROTOCOL_RECEIVER_REPORT_H */
