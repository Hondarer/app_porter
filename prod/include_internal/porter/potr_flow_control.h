/**
 *******************************************************************************
 *  @file           potr_flow_control.h
 *  @brief          受信側の通知キューの占有量に基づくフロー制御を管理します。
 *
 *  受信側は、相手ごとに通知キューの占有量 (コールバックから復帰していない DATA のバイト数) を数えます。
 *  占有量が要求のしきい値を超えたら抑制の要求を、解除のしきい値を下回ったら解除を、
 *  フロー制御パケットで送信側へ伝えます。\n
 *  すべてのフロー制御パケットには、「この通番まで送ってよい」という送出上限を載せます。
 *  送信側は送出上限に達したら自分で止まるため、抑制の要求が届くまでの遅れや喪失があっても、
 *  占有量が要求のしきい値の付近で止まります。\n
 *  相手は、N:1 モードではピアごと、それ以外ではハンドルの通信相手 1 つです。\n
 *  再送を行う UDP の通信種別の受信側は、容量の設定によらず、OS の受信バッファーに収まると見積もった
 *  DATA パケットの数 (受信バッファーの幅) で送出上限の許可数を抑えます。\n
 *  さらに、両端の window_size の小さいほうから 1 を引いた数を超えて許可しません。送信側に控えがない番号と、
 *  受信側が受け取れない番号を送らせないためです。\n
 *  multicast と broadcast でも、受信者の全員が送出上限を知らせます。
 *******************************************************************************
 */
#ifndef POTR_FLOW_CONTROL_H
#define POTR_FLOW_CONTROL_H
#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>
#include <porter/porter_const.h>
#include <porter/infra/time.h>
#include <porter/potr_type_properties.h>
#include <porter/porter_type.h>

/**
 *  送信側が保持する送出上限の状態を表す上位 32 ビットのマスクと値。
 *  1 つの 64 ビット値にまとめるのは、受信スレッドの書き込みと送信スレッドの読み取りをアトミックに 1 回で行うためである。
 *  - 未通知 (0): 下位 32 ビットは基準通番 (最初に割り当てた通番)。有効な上限は「基準通番 + 初期の幅」(flow_initial_width())。
 *  - 上限あり (1): 下位 32 ビットは相手から受けた送出上限。
 *  - 上限なし (2): 相手から「上限なし」を受けた。相手のセッションが変わるまで制限しない。
 *  - 相手なし (3): 止まったまま有効期限の間、相手から何も届かなかった。制限しないが、パケットが届いたら未通知へ戻す。
 */
#define POTR_FLOW_SEND_LIMIT_STATE_MASK 0xFFFFFFFF00000000ULL
#define POTR_FLOW_SEND_LIMIT_UNNOTIFIED 0x0000000000000000ULL
#define POTR_FLOW_SEND_LIMIT_HELD       0x0000000100000000ULL
#define POTR_FLOW_SEND_LIMIT_UNLIMITED  0x0000000200000000ULL
#define POTR_FLOW_SEND_LIMIT_NO_PEER    0x0000000300000000ULL

/** 送信側が相手から最初の通知を受けるまでの初期の幅の上限 [パケット]。POTR_FLOW_RECEIVE_BUFFER_WIDTH_MIN と同じ値だが、意味が異なるため別定数とする。 */
#define POTR_FLOW_INITIAL_WIDTH 4U

/** 送出上限または初期の幅で止まり始めてから、最初の問い合わせを送出するまでの時間 [ms]。 */
#define POTR_FLOW_QUERY_INITIAL_INTERVAL_MS 10U

/** 問い合わせの送出し直しで、間隔を延ばす倍率。 */
#define POTR_FLOW_QUERY_BACKOFF_MULTIPLIER 2U

static_assert(POTR_FLOW_QUERY_BACKOFF_MULTIPLIER == 2U, "porter: query backoff must double");

static_assert((POTR_FLOW_SEND_LIMIT_HELD & (uint64_t)UINT32_MAX) == 0ULL &&
                  POTR_FLOW_SEND_LIMIT_HELD > (uint64_t)UINT32_MAX,
              "porter: POTR_FLOW_SEND_LIMIT_HELD must not overlap the 32-bit sequence number");

/** 送信側の送出上限の判定結果。 */
typedef enum potr_internal_send_limit_state
{
    POTR_SEND_LIMIT_OPEN = 0,    /**< 送出上限を保持していない、または送出上限に達していない。 */
    POTR_SEND_LIMIT_REACHED = 1, /**< 送出上限に達しており、止まった時点から有効期限が経過していない。 */
    POTR_SEND_LIMIT_EXPIRED = 2  /**< 送出上限に達して止まった時点から、次のパケットを受けずに有効期限が経過した。 */
} potr_internal_send_limit_state;

/**
 *  @brief          送信ウィンドウの控えの数から決まる、送ってよい範囲の上限を返します。
 *
 *  範囲が控えの数以上になると、受信側が再送を求めた時点で、控えが新しいデータで上書きされ、再送できなくなります。\n
 *  1 を引くのは、範囲の判定の後に送出した 1 パケットの分の余裕です。
 *
 *  @param[in]      window_size  window_size の値 (2 以上)。
 *  @return         範囲の上限 [パケット]。window_size が 2 未満の場合は 1。失敗モードのない計算のため共通結果コードの適用対象外。
 */
static inline uint32_t flow_window_width(uint32_t window_size)
{
    return (window_size >= 2U) ? window_size - 1U : 1U;
}

/**
 *  @brief          送信側が、最初の通知を受ける前に送ってよい数 (初期の幅) を返します。
 *  @param[in]      type         通信種別。
 *  @param[in]      window_size  自局の window_size の値。
 *  @return         再送を行う UDP の通信種別では、POTR_FLOW_INITIAL_WIDTH と「window_size − 1」の小さいほう。
 *                  それ以外では POTR_FLOW_INITIAL_WIDTH。失敗モードのない計算のため共通結果コードの適用対象外。
 */
static inline uint32_t flow_initial_width(potr_type type, uint32_t window_size)
{
    const uint32_t window_width = flow_window_width(window_size);

    if (is_reliable_udp_type(type) && window_width < POTR_FLOW_INITIAL_WIDTH)
    {
        return window_width;
    }

    return POTR_FLOW_INITIAL_WIDTH;
}

/**
 *  @brief          送信側が、相手から受けた送出上限 (または未通知時の初期の幅) に達しているかを判定します。
 *
 *  通番は循環を考慮した差で比較します。送出上限は、同じ通知の重複と古い通知の喪失で判定が変わらないよう、
 *  バイト数ではなく通番で表します。\n
 *  状態が「上限なし」(POTR_FLOW_SEND_LIMIT_UNLIMITED) または「相手なし」(POTR_FLOW_SEND_LIMIT_NO_PEER) の場合は
 *  制限せず POTR_SEND_LIMIT_OPEN を返します。\n
 *  状態が「未通知」(POTR_FLOW_SEND_LIMIT_UNNOTIFIED) の場合は、「下位 32 ビット + initial_width」を上限とします。\n
 *  状態が「上限あり」(POTR_FLOW_SEND_LIMIT_HELD) の場合は、下位 32 ビットを上限とします。\n
 *  止まった時点 (stalled_at) と最後にパケットを受けた時刻 (received_at) の遅い方から
 *  有効期限が経過した場合は POTR_SEND_LIMIT_EXPIRED を返します。
 *
 *  @param[in]      send_limit  保持している送出上限 (上位 32 ビットの状態と下位 32 ビットの通番の組)。
 *  @param[in]      initial_width 初期の幅 [パケット] (flow_initial_width())。
 *  @param[in]      received_at 最後に判定対象パケットを受けた時刻。未設定は受けていないことを表し、起点に使いません。
 *  @param[in,out]  stalled_at  送出上限に達して止まった時刻 (未設定は止まっていない)。
 *                              送出上限に達した最初の判定で now を設定し、達していなければ未設定へ戻します。NULL は許可しません。
 *  @param[in]      next_seq    次に割り当てる DATA の通番。
 *  @param[in]      now         現在の単調増加時刻。
 *  @param[in]      lifetime    有効期限。
 *  @param[out]     until       POTR_SEND_LIMIT_REACHED の場合に、送出上限を破棄する時刻の格納先。
 *                              それ以外の場合は変更しません。NULL は許可しません。
 *  @param[out]     allowance   POTR_SEND_LIMIT_OPEN の場合に、送出上限に達するまでに送出できる DATA のパケット数の格納先。
 *                              上限を保持していない場合とそれ以外の結果では UINT32_MAX を格納します。NULL は許可しません。
 *  @return         判定結果。失敗モードのない判定のため共通結果コードの適用対象外。
 *
 *  @par            スレッド セーフ
 *  値だけを扱う関数です。stalled_at の排他は呼び出し元が行います。
 */
static inline potr_internal_send_limit_state
flow_send_limit_judge(uint64_t send_limit, uint32_t initial_width, potr_internal_optional_monotonic_time received_at,
                      potr_internal_optional_monotonic_time *stalled_at, uint32_t next_seq, cplat_monotonic_time now,
                      cplat_timespan lifetime, cplat_monotonic_time *until, uint32_t *allowance)
{
    uint64_t state = send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK;
    uint32_t limit;
    cplat_monotonic_time since;
    cplat_monotonic_time deadline;
    int order;

    *allowance = UINT32_MAX;

    if (state == POTR_FLOW_SEND_LIMIT_UNLIMITED || state == POTR_FLOW_SEND_LIMIT_NO_PEER)
    {
        potr_internal_optional_monotonic_time_clear(stalled_at);
        return POTR_SEND_LIMIT_OPEN;
    }

    if (state == POTR_FLOW_SEND_LIMIT_UNNOTIFIED)
    {
        limit = (uint32_t)(send_limit & 0xFFFFFFFFU) + initial_width;
    }
    else
    {
        limit = (uint32_t)(send_limit & 0xFFFFFFFFU);
    }

    /* 通番は循環するため、差を符号付きで見て、送出上限が次の通番より先にあるかを判定する。 */
    if ((int32_t)(limit - next_seq) > 0)
    {
        potr_internal_optional_monotonic_time_clear(stalled_at);
        *allowance = limit - next_seq;
        return POTR_SEND_LIMIT_OPEN;
    }

    if (!potr_internal_optional_monotonic_time_is_set(stalled_at))
    {
        potr_internal_optional_monotonic_time_set(stalled_at, now);
    }

    since = stalled_at->value;
    if (potr_internal_optional_monotonic_time_is_set(&received_at) &&
        cplat_monotonic_time_compare(&received_at.value, &since, &order) == CPLAT_OK && order > 0)
    {
        since = received_at.value;
    }

    if (cplat_monotonic_time_add_timespan(&since, &lifetime, &deadline) != CPLAT_OK)
    {
        return POTR_SEND_LIMIT_EXPIRED;
    }

    if (cplat_monotonic_time_compare(&deadline, &now, &order) != CPLAT_OK)
    {
        return POTR_SEND_LIMIT_EXPIRED;
    }

    if (order > 0)
    {
        *until = deadline;
        return POTR_SEND_LIMIT_REACHED;
    }

    return POTR_SEND_LIMIT_EXPIRED;
}

/**
 *  @brief          上限あり (POTR_FLOW_SEND_LIMIT_HELD) の送出上限を、「next_seq + 初期の幅」との小さいほうへ縮めます。
 *
 *  送信が途切れた後に未使用の許可を減らすために使います。上限あり以外の状態 (未通知、上限なし、相手なし) は
 *  変更せずそのまま返します。通番は循環を考慮した差で比較します。
 *
 *  @param[in]      send_limit  現在の送出上限の状態と通番の組。
 *  @param[in]      next_seq    次に割り当てる DATA の通番。
 *  @param[in]      initial_width 初期の幅 [パケット] (flow_initial_width())。
 *  @return         縮めた後の送出上限の状態と通番の組。失敗モードのない計算のため共通結果コードの適用対象外。
 */
static inline uint64_t flow_send_limit_clamp_initial(uint64_t send_limit, uint32_t next_seq, uint32_t initial_width)
{
    uint32_t held;
    uint32_t cap;

    if ((send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK) != POTR_FLOW_SEND_LIMIT_HELD)
    {
        return send_limit;
    }

    held = (uint32_t)(send_limit & 0xFFFFFFFFU);
    cap = next_seq + initial_width;

    /* 通番は循環するため、差を符号付きで見て小さいほうを選ぶ。 */
    if ((int32_t)(cap - held) < 0)
    {
        return POTR_FLOW_SEND_LIMIT_HELD | (uint64_t)cap;
    }

    return send_limit;
}

/** 受信バッファーの幅の下限 [パケット]。 */
#define POTR_FLOW_RECEIVE_BUFFER_WIDTH_MIN 4U

/** N:1 モードで順番の許可へ切り替えるピアごとの幅のしきい値、および 1 回の順番の許可のパケット数 [パケット]。 */
#define POTR_FLOW_TURN_WIDTH 4U

/**
 * 順番の許可で、DATA の受理により補充を試みる契機となる残りパケット数の上限 [パケット]。
 * 許可の残りがこの値を上回る値からこの値以下へ減った時点で、枠に余裕があれば補充を試みる。
 * POTR_FLOW_TURN_WIDTH / 2U で半分消費時の補充、0U で使い切った時点の補充となる。
 */
#define POTR_FLOW_TURN_REFILL_TRIGGER_REMAINING 0U

/**
 * 順番の許可で、補充の対象とするピアの残りパケット数の上限 [パケット]。
 * 補充の試行時に、許可の残りがこの値以下のピアへ、最も長く許可を受けていない順に空いた枠を配る。
 */
#define POTR_FLOW_TURN_REFILL_CANDIDATE_REMAINING (POTR_FLOW_TURN_WIDTH / 2U)

/** 受信バッファーの幅の計算で、1 パケットの見積もりに加える管理情報の量 [byte]。 */
#define POTR_FLOW_RECEIVE_BUFFER_OVERHEAD 2048U

static_assert(POTR_FLOW_RECEIVE_BUFFER_WIDTH_MIN >= 1U && POTR_FLOW_RECEIVE_BUFFER_OVERHEAD > 0U,
              "porter: receive buffer width parameters must be positive");
static_assert(POTR_FLOW_TURN_WIDTH >= 1U && POTR_FLOW_TURN_WIDTH <= POTR_FLOW_RECEIVE_BUFFER_WIDTH_MIN,
              "porter: POTR_FLOW_TURN_WIDTH must be between 1 and POTR_FLOW_RECEIVE_BUFFER_WIDTH_MIN");
static_assert((POTR_FLOW_TURN_REFILL_TRIGGER_REMAINING + 1U) <= (POTR_FLOW_TURN_REFILL_CANDIDATE_REMAINING + 1U) &&
                  POTR_FLOW_TURN_REFILL_CANDIDATE_REMAINING < POTR_FLOW_TURN_WIDTH,
              "porter: turn refill thresholds must satisfy trigger <= candidate < POTR_FLOW_TURN_WIDTH");

/**
 * 抑制中の状態を確認し直すまでの待機の上限 [ms]。
 * 送信スレッドは、抑制の要求で止まっている間、抑制の状態と close の開始を、この時間以内に確認し直す
 * (potr_internal_flow_control_suppressed() が返す待機時間の上限)。
 */
#define POTR_INTERNAL_FLOW_RECHECK_MS 50

static_assert(POTR_INTERNAL_FLOW_RECHECK_MS > 0 && POTR_INTERNAL_FLOW_RECHECK_MS < INT_MAX,
              "porter: POTR_INTERNAL_FLOW_RECHECK_MS out of range");

/**
 * N:1 モードで、止める状態のピアを待っている間に、状態を確認し直すまでの待機の上限 [ms]。
 * 送信の呼び出し (potr_service_send) と、保留中のエントリがある送信スレッドが使う。
 * 相手の送出上限または初期の幅で止まっている間の問い合わせを、最初の問い合わせまでの時間
 * (POTR_FLOW_QUERY_INITIAL_INTERVAL_MS) の精度で送出するため、同じ値にする。
 */
#define POTR_INTERNAL_FLOW_LIMIT_RECHECK_MS ((int)POTR_FLOW_QUERY_INITIAL_INTERVAL_MS)

static_assert(POTR_INTERNAL_FLOW_LIMIT_RECHECK_MS > 0 &&
                  POTR_INTERNAL_FLOW_LIMIT_RECHECK_MS <= POTR_INTERNAL_FLOW_RECHECK_MS,
              "porter: POTR_INTERNAL_FLOW_LIMIT_RECHECK_MS out of range");

/** 百分率 [%] の上限。 */
#define POTR_PERCENT_MAX 100U

/** 百分率で求めた値を切り上げるために、割る前に加える値。 */
#define POTR_PERCENT_CEIL_OFFSET (POTR_PERCENT_MAX - 1U)

static_assert(POTR_PERCENT_MAX == 100U, "porter: POTR_PERCENT_MAX must be 100");

/**
 * 止めていない間の積算の減算率の分母。
 * 積算は時間幅で保持します。止めている間は経過時間を加算し、止めていない間は経過時間を同じ速さで減算します。
 * 1 個の相手のために全体が半分より遅くなる状態が続くと、積算が増えます。これより大きい値にすると、間に合っている相手まで、
 * 一時的な遅れの積み重ねで対象になります。
 */
#define POTR_FLOW_ACCUM_DECAY_DIVISOR 1U

/* ピア識別子で参照する、送出可能な状態の記録の件数。衝突時はロック下の判定へ戻る。 */
#define POTR_FLOW_PEER_READY_CACHE_COUNT 1024U

static_assert((POTR_FLOW_PEER_READY_CACHE_COUNT & (POTR_FLOW_PEER_READY_CACHE_COUNT - 1U)) == 0U,
              "porter: peer ready cache size must be a power of two");

/* 送出可能な状態の記録で「記録なし」を表すナノ秒部の印。正規範囲外の値のため、読み取りは不一致として扱う。 */
#define POTR_FLOW_PEER_READY_NANOSECONDS_NONE UINT32_MAX

/** N:1 モードで 1 回の周期判定で切断対象として収集するピア数の上限。 */
#define POTR_FLOW_SLOW_PEER_BATCH_MAX 64U

/**
 * N:1 モードで、全体を妨げている遅いピアとして切断したセッションの受け入れ拒否記録の上限数。
 * 除外する数の上限は接続中のピア数で変わるため固定長とし、既定の max_peers (POTR_DEFAULT_MAX_PEERS = 1024) と
 * 既定の割合 (10% -> 102) を収めつつ、コンテキスト内の固定配列と線形探索を小さく保つ 128 とする。
 * 保持数は記録時点の除外上限と物理上限の小さいほう (下限 1)。除外上限が 128 を超えても 128 件までしか保持しない。
 */
#define POTR_FLOW_SLOW_PEER_REJECT_MAX 128U

static_assert(POTR_FLOW_ACCUM_DECAY_DIVISOR == 1U, "porter: POTR_FLOW_ACCUM_DECAY_DIVISOR must be 1");
static_assert(POTR_FLOW_SLOW_PEER_BATCH_MAX >= 1U && POTR_FLOW_SLOW_PEER_BATCH_MAX <= 256U,
              "porter: POTR_FLOW_SLOW_PEER_BATCH_MAX out of range");
static_assert(POTR_FLOW_SLOW_PEER_REJECT_MAX >= POTR_FLOW_SLOW_PEER_BATCH_MAX &&
                  POTR_FLOW_SLOW_PEER_REJECT_MAX <= 1024U,
              "porter: POTR_FLOW_SLOW_PEER_REJECT_MAX out of range");

/**
 *  前回の積算の判定の時点での、相手 (受信者またはピア) の状態。
 *  判定から次の判定までの区間を、積算へどう反映するかと、「全体が遅い間」の判定の数に含めるかを決めます。
 */
typedef enum potr_internal_flow_stall_kind
{
    POTR_FLOW_STALL_NONE = 0,    /**< 止める状態ではない。積算を減算し、数に含めない。 */
    POTR_FLOW_STALL_COUNTED = 1, /**< 止める状態である。積算へ加算し、数に含める。 */
    POTR_FLOW_STALL_HELD =
        2 /**< 有効な要求の理由が通信記録だけで、止める状態である。積算を変えず (加算も減算もしない)、数に含めない。 */
} potr_internal_flow_stall_kind;

/**
 *  @brief          抑制の要求の理由が、通信記録だけかを返します。
 *  @param[in]      reasons     最後に受けた要求の理由 (POTR_FLOW_CONTROL_REASON_*)。
 *  @return         通信記録の理由があり、容量の理由がない場合は 1、それ以外は 0。
 *                  失敗モードのない述語のため共通結果コードの適用対象外。
 *
 *  通信記録だけを理由とする要求は、受信が追い付いていないことを意味しません。
 *  要求に従って新しい DATA の送出を止めますが、相手の除外と切断の根拠にはしません。
 */
static inline int flow_request_is_trace_only(uint8_t reasons)
{
    return (reasons & POTR_FLOW_CONTROL_REASON_TRACE) != 0U && (reasons & POTR_FLOW_CONTROL_REASON_CAPACITY) == 0U;
}

/**
 *  @brief          相手の現在の状態を、積算の判定で使う区分へ分けます。
 *  @param[in]      stopping        止める状態 (有効な要求がある、または送出上限に達している) の場合は非 0。
 *  @param[in]      request_valid   有効な (期限内の) 要求がある場合は非 0。
 *  @param[in]      reasons         最後に受けた要求の理由 (POTR_FLOW_CONTROL_REASON_*)。
 *  @return         区分。失敗モードのない分類のため共通結果コードの適用対象外。
 *
 *  有効な要求の理由が通信記録だけの間は、送出上限に達していても POTR_FLOW_STALL_HELD とします。
 *  要求中の相手は送出上限の更新を単独では送らないため、要求の再送までの間、送出上限への到達が通信記録のために続くことが
 *  あるためです。
 */
static inline potr_internal_flow_stall_kind flow_stall_classify(int stopping, int request_valid, uint8_t reasons)
{
    if (stopping == 0)
    {
        return POTR_FLOW_STALL_NONE;
    }

    if (request_valid != 0 && flow_request_is_trace_only(reasons))
    {
        return POTR_FLOW_STALL_HELD;
    }

    return POTR_FLOW_STALL_COUNTED;
}

/** N:1 モードで遅いピアとして切断したセッションの受け入れ拒否記録の 1 エントリ。 */
typedef struct potr_internal_slow_peer_reject_entry
{
    cplat_utc_time session_ts;            /**< 切断したピアのセッション開始時刻。 */
    cplat_monotonic_time disconnected_at; /**< 切断した単調増加時刻。 */
    uint64_t record_seq;                  /**< 記録順の連番 (同時刻の古い順判定に使用)。 */
    uint32_t session_id;                  /**< 切断したピアのセッション識別子。 */
    uint8_t active;                       /**< 1: 有効な記録, 0: 未使用。 */
    uint8_t drop_logged;                  /**< 1: 期間内のパケット破棄を INFO へ記録済み, 0: 未記録。 */
    uint8_t _pad[2];                      /**< パディング (構造体を 8 [byte] 境界に揃える)。 */
} potr_internal_slow_peer_reject_entry;

/**
 *  @brief          除外または切断できる相手 (受信者またはピア) の数の上限を求めます。
 *
 *  上限は「excluded_count」と「active × excluded_percent ÷ 100 (切り捨て)」の大きいほうとします。
 *  ただし、「active − 1」を超えません (active が 0 または 1 の場合は 0)。
 *  無効 (0) の項目は 0 として計算し、両方が 0 の場合は 0 を返します。
 *
 *  @param[in]      active              活動中の受信者数 (1 対 N) または接続中のピア数 (N 対 1)。
 *  @param[in]      excluded_count      除外または切断する数の上限 [台]。0 = 無効。
 *  @param[in]      excluded_percent    除外または切断する数の上限 [%]。0 = 無効。
 *  @return         除外または切断する数の上限 [台]。失敗モードのない計算のため結果コードの対象外です。
 */
static inline size_t flow_excluded_limit(size_t active, uint32_t excluded_count, uint32_t excluded_percent)
{
    size_t by_count = (size_t)excluded_count;
    size_t by_percent;
    size_t limit;

    if (active <= 1U)
    {
        return 0U;
    }

    by_percent = (size_t)(((uint64_t)active * (uint64_t)excluded_percent) / (uint64_t)POTR_PERCENT_MAX);
    limit = (by_count > by_percent) ? by_count : by_percent;

    if (limit > active - 1U)
    {
        limit = active - 1U;
    }

    return limit;
}

/**
 *  @brief          止める状態の積算を、経過時間に応じて更新します。
 *
 *  全体の送出時間のうち半分までの停止を一時的な遅れとして受け入れ、それを超える遅い相手だけを
 *  除外または切断するための積算式です。
 *  - stalled が非 0 (止める状態): 積算 + 経過時間
 *  - stalled が 0 (止めていない、または全体が遅い): 積算 − 経過時間 (0 を下回らない)
 *
 *  @param[in]      accum 現在の積算。
 *  @param[in]      elapsed 前回の判定からの経過時間。
 *  @param[in]      stalled     止める状態として加算する場合は非 0、減算する場合は 0。
 *  @return         更新後の積算。失敗モードのない計算のため結果コードの対象外です。
 */
static inline cplat_timespan flow_stall_accum_update(cplat_timespan accum, cplat_timespan elapsed, int stalled)
{
    cplat_timespan result;
    int compare = 0;

    if (stalled != 0)
    {
        if (cplat_timespan_add(&accum, &elapsed, &result) == CPLAT_OK)
        {
            return result;
        }

        return accum;
    }

    if (cplat_timespan_compare(&accum, &elapsed, &compare) != CPLAT_OK)
    {
        return accum;
    }

    if (compare <= 0 || cplat_timespan_subtract(&accum, &elapsed, &result) != CPLAT_OK)
    {
        return cplat_timespan_zero();
    }

    return result;
}

/**
 *  @brief          OS の受信バッファーの大きさから、受信バッファーの幅 (収まると見積もった DATA パケットの数) を求めます。
 *
 *  パケット長 = ヘッダー長 + 相手が送る 1 パケットのペイロードの最大長 + 認証タグ長 (暗号化の有無によらず加える)、
 *  1 パケットの見積もり = 2 × パケット長 + POTR_FLOW_RECEIVE_BUFFER_OVERHEAD、
 *  幅 = OS の受信バッファーの大きさ × percent ÷ 100 ÷ 1 パケットの見積もり (切り捨て) です。\n
 *  Linux は、受信したパケットを、データの長さではなく、管理情報を含む確保済みの領域の大きさで数えます。
 *  領域は 2 のべき乗の大きさで確保されるため、最大でデータの長さの約 2 倍に管理情報を加えた量になります。
 *  見積もりは、この数え方に対する安全側の値です。
 *  see: https://man7.org/linux/man-pages/man7/socket.7.html \n
 *  N:1 モードのピア数による分割と、下限 (POTR_FLOW_RECEIVE_BUFFER_WIDTH_MIN) の適用は、呼び出し元が行います。
 *
 *  @param[in]      buffer_size OS の受信バッファーの大きさ [byte] (SO_RCVBUF で取得した値)。
 *  @param[in]      percent     幅の計算に使う割合 [%] (1〜100)。
 *  @param[in]      payload     相手が送る 1 パケットのペイロードの最大長 [byte]。
 *  @return         受信バッファーの幅 [パケット]。失敗モードのない計算のため共通結果コードの適用対象外。
 */
static inline uint64_t flow_receive_buffer_width(uint64_t buffer_size, uint32_t percent, uint32_t payload)
{
    uint64_t packet_size = (uint64_t)POTR_PACKET_HEADER_WIRE_SIZE + (uint64_t)payload + (uint64_t)POTR_CRYPTO_TAG_SIZE;
    uint64_t estimate = 2U * packet_size + (uint64_t)POTR_FLOW_RECEIVE_BUFFER_OVERHEAD;

    /* buffer_size は int の範囲 (SO_RCVBUF)、percent は 100 以下のため、乗算は 64 ビットで桁あふれしない。 */
    return buffer_size * (uint64_t)percent / 100U / estimate;
}

struct potr_internal_peer_context;
struct potr_internal_trace_request_resource_ops;

/**
 *  @brief  サービス定義とグローバル設定を重ねた、フロー制御の実効設定。
 */
typedef struct potr_internal_flow_control_config
{
    uint32_t capacity;                  /**< 通知キューの容量 [byte]。0 = 受信側のフロー制御は無効。 */
    uint32_t suppress_percent;          /**< 抑制を要求するしきい値 [%]。 */
    uint32_t resume_percent;            /**< 解除するしきい値 [%]。 */
    uint32_t _pad_before_time;          /**< パディング (時間幅を 8 [byte] 境界に揃える)。 */
    cplat_timespan request_interval;    /**< 抑制の要求の再送周期。 */
    cplat_timespan request_lifetime;    /**< 抑制の要求の有効期限。 */
    uint32_t excluded_receiver_count;   /**< 除外または切断する数の上限 [台]。0 = 無効。 */
    uint32_t excluded_receiver_percent; /**< 除外または切断する数の上限 [%]。0 = 無効。 */
    cplat_timespan grace;               /**< 遅い相手が全体を止めてよい猶予時間。 */
    uint32_t
        receive_buffer_percent; /**< 受信バッファーの幅の計算に使う割合 [%]。0 = OS の受信バッファーに基づく送出上限を使わない (無効、または対象外の通信種別と役割)。 */
    uint32_t
        window_limited; /**< 許可数を、両端の window_size で抑えるか (1: 抑える)。再送を行う UDP で送出上限を知らせる受信側だけが 1。 */
} potr_internal_flow_control_config;

/**
 *  @brief          フロー制御の各項目の実効値だけを解決します (範囲・制約の検査は行いません)。
 *
 *  @param[in]      service                 サービス定義。NULL は不可。
 *  @param[in]      global                  グローバル設定。NULL は不可。
 *  @param[in]      role                    役割。
 *  @param[in]      effective_health_interval 解決済みの実効ヘルス チェック間隔と制御状態。NULL 可。
 *  @param[out]     config                  解決した実効値の格納先。NULL は不可。
 *  @param[out]     disabled_error_mask_out POTR_FLOW_CONTROL_DISABLED が許可されない項目に
 *                                          指定されていた場合に対応するビットを立てます。NULL 可。
 *                                          (bit 0: capacity, bit 1: suppress, bit 2: resume,
 *                                           bit 3: request_interval, bit 4: request_lifetime,
 *                                           bit 5: grace, bit 8: global capacity に DISABLED)。
 *  @return         POTR_OK または NULL 引数時は POTR_ERR_INVALID_ARGUMENT。
 */
static inline int potr_internal_flow_control_resolve_values(const potr_service_def *service,
                                                            const potr_global_config *global, potr_role role,
                                                            const potr_time_setting *effective_health_interval,
                                                            potr_internal_flow_control_config *config,
                                                            uint32_t *disabled_error_mask_out)
{
    uint32_t err_mask = 0U;
    uint32_t recv_buf_pct;
    int notifies_send_limit;

    if (disabled_error_mask_out != NULL)
    {
        *disabled_error_mask_out = 0U;
    }

    if (service == NULL || global == NULL || config == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    memset(config, 0, sizeof(*config));

    if (is_raw_type(service->type))
    {
        return POTR_OK;
    }

    /* capacity (service は -1 可、global は -1 不可) */
    if (global->flow_control_capacity == POTR_FLOW_CONTROL_DISABLED)
    {
        err_mask |= (1U << 8U);
    }

    if (service->flow_control_capacity == POTR_FLOW_CONTROL_DISABLED)
    {
        config->capacity = 0U;
    }
    else if (service->flow_control_capacity != 0U)
    {
        config->capacity = service->flow_control_capacity;
    }
    else if (global->flow_control_capacity != POTR_FLOW_CONTROL_DISABLED)
    {
        config->capacity = global->flow_control_capacity;
    }

    /* suppress_percent (-1 不可) */
    if (global->flow_control_suppress_percent == POTR_FLOW_CONTROL_DISABLED ||
        service->flow_control_suppress_percent == POTR_FLOW_CONTROL_DISABLED)
    {
        err_mask |= (1U << 1U);
    }
    else if (service->flow_control_suppress_percent != 0U)
    {
        config->suppress_percent = service->flow_control_suppress_percent;
    }
    else if (global->flow_control_suppress_percent != 0U)
    {
        config->suppress_percent = global->flow_control_suppress_percent;
    }
    else
    {
        config->suppress_percent = (uint32_t)POTR_DEFAULT_FLOW_CONTROL_SUPPRESS_PERCENT;
    }

    /* resume_percent (-1 不可) */
    if (global->flow_control_resume_percent == POTR_FLOW_CONTROL_DISABLED ||
        service->flow_control_resume_percent == POTR_FLOW_CONTROL_DISABLED)
    {
        err_mask |= (1U << 2U);
    }
    else if (service->flow_control_resume_percent != 0U)
    {
        config->resume_percent = service->flow_control_resume_percent;
    }
    else if (global->flow_control_resume_percent != 0U)
    {
        config->resume_percent = global->flow_control_resume_percent;
    }
    else
    {
        config->resume_percent = (uint32_t)POTR_DEFAULT_FLOW_CONTROL_RESUME_PERCENT;
    }

    /* Flow-control durations do not accept DISABLED. Service INHERIT selects the global setting. */
    {
        potr_time_setting setting = service->flow_control_request_interval;
        if (setting.control == POTR_TIME_CONTROL_INHERIT)
        {
            setting = global->flow_control_request_interval;
        }

        if (setting.control != POTR_TIME_CONTROL_VALUE)
        {
            err_mask |= (1U << 3U);
        }
        else
        {
            config->request_interval = setting.value;
        }
    }

    {
        potr_time_setting setting = service->flow_control_request_lifetime;
        if (setting.control == POTR_TIME_CONTROL_INHERIT)
        {
            setting = global->flow_control_request_lifetime;
        }

        if (setting.control != POTR_TIME_CONTROL_VALUE)
        {
            err_mask |= (1U << 4U);
        }
        else
        {
            config->request_lifetime = setting.value;
        }
    }

    {
        potr_time_setting setting = service->flow_control_grace;
        if (setting.control == POTR_TIME_CONTROL_INHERIT)
        {
            setting = global->flow_control_grace;
        }

        if (setting.control != POTR_TIME_CONTROL_VALUE)
        {
            err_mask |= (1U << 5U);
        }
        else
        {
            config->grace = setting.value;
        }
    }

    /* excluded_receiver_count / excluded_receiver_percent (両方とも -1 可、0 = 既定値) */
    if (service->flow_control_excluded_receiver_count == POTR_FLOW_CONTROL_DISABLED)
    {
        config->excluded_receiver_count = 0U;
    }
    else if (service->flow_control_excluded_receiver_count != 0U)
    {
        config->excluded_receiver_count = service->flow_control_excluded_receiver_count;
    }
    else if (global->flow_control_excluded_receiver_count == POTR_FLOW_CONTROL_DISABLED)
    {
        config->excluded_receiver_count = 0U;
    }
    else if (global->flow_control_excluded_receiver_count != 0U)
    {
        config->excluded_receiver_count = global->flow_control_excluded_receiver_count;
    }
    else
    {
        config->excluded_receiver_count = (uint32_t)POTR_DEFAULT_FLOW_CONTROL_EXCLUDED_RECEIVER_COUNT;
    }

    if (service->flow_control_excluded_receiver_percent == POTR_FLOW_CONTROL_DISABLED)
    {
        config->excluded_receiver_percent = 0U;
    }
    else if (service->flow_control_excluded_receiver_percent != 0U)
    {
        config->excluded_receiver_percent = service->flow_control_excluded_receiver_percent;
    }
    else if (global->flow_control_excluded_receiver_percent == POTR_FLOW_CONTROL_DISABLED)
    {
        config->excluded_receiver_percent = 0U;
    }
    else if (global->flow_control_excluded_receiver_percent != 0U)
    {
        config->excluded_receiver_percent = global->flow_control_excluded_receiver_percent;
    }
    else
    {
        config->excluded_receiver_percent = (uint32_t)POTR_DEFAULT_FLOW_CONTROL_EXCLUDED_RECEIVER_PERCENT;
    }

    /* receive_buffer_percent (両方とも -1 可、0 = 既定値、対象外種別/役割は 0) */
    if (service->flow_control_receive_buffer_percent == POTR_FLOW_CONTROL_DISABLED)
    {
        recv_buf_pct = 0U;
    }
    else if (service->flow_control_receive_buffer_percent != 0U)
    {
        recv_buf_pct = service->flow_control_receive_buffer_percent;
    }
    else if (global->flow_control_receive_buffer_percent == POTR_FLOW_CONTROL_DISABLED)
    {
        recv_buf_pct = 0U;
    }
    else if (global->flow_control_receive_buffer_percent != 0U)
    {
        recv_buf_pct = global->flow_control_receive_buffer_percent;
    }
    else
    {
        recv_buf_pct = (uint32_t)POTR_DEFAULT_FLOW_CONTROL_RECEIVE_BUFFER_PERCENT;
    }

    /* 再送を行う UDP で、送出上限を知らせる受信側か。一対多の受信者は、受信報告を送る構成だけが知らせる。 */
    notifies_send_limit = is_bidirectional_udp_type(service->type) ||
                          (role == POTR_ROLE_RECEIVER &&
                           (service->type == POTR_TYPE_UNICAST ||
                            (type_uses_shared_destination(service->type) && effective_health_interval != NULL &&
                             effective_health_interval->control == POTR_TIME_CONTROL_VALUE &&
                             !cplat_timespan_is_zero(effective_health_interval->value))));

    if (recv_buf_pct <= POTR_PERCENT_MAX && notifies_send_limit == 0)
    {
        recv_buf_pct = 0U;
    }

    config->receive_buffer_percent = recv_buf_pct;
    config->window_limited = (notifies_send_limit != 0) ? 1U : 0U;

    if (disabled_error_mask_out != NULL)
    {
        *disabled_error_mask_out = err_mask;
    }

    return POTR_OK;
}

#ifdef __cplusplus
extern "C"
{
#endif
    /**
     *  @brief          フロー制御の実効設定を決定し、検査します。
     *
     *  サービス側の 0 はグローバル設定の値を使用します。サービス側の POTR_FLOW_CONTROL_DISABLED は、
     *  容量、除外する数の上限 (台数と割合)、受信バッファーの幅の割合に限り
     *  「無効」(0) として扱います。除外する数の上限 (台数と割合) と受信バッファーの幅の割合は、
     *  グローバル設定の POTR_FLOW_CONTROL_DISABLED も「無効」(0) として扱い、グローバル設定の 0 は既定値とします。\n
     *  除外する数の上限の割合は 100 以下、受信バッファーの幅の割合は無効でなければ 1 から 100 であることを検査します。\n
     *  受信バッファーの幅の割合は、OS の受信バッファーに基づく送出上限を使わない場合に 0 とします。
     *  使う受信側は、unicast、multicast、broadcast の受信者 (multicast と broadcast は実効ヘルス チェック間隔が正の場合だけ)、
     *  unicast_bidir と unicast_bidir_n1 の両方の役割です。同じ受信側が、window_size による制限 (window_limited) も使います。\n
     *  再送周期、有効期限、猶予時間は、正の有限時間幅であることを検査します。
     *  容量が 0 でない場合は、要求のしきい値から容量までの余裕 (容量 − 容量 × 要求のしきい値 ÷ 100) が
     *  max_message_size 以上であることを検査します。\n
     *  RAW 系の通信種別では、設定を検査せず、容量を 0 (無効) とします。
     *
     *  @param[in]      service             サービス定義。
     *  @param[in]      global              グローバル設定。
     *  @param[in]      role                役割。
     *  @param[in]      effective_health_interval 通信種別とサービス上書きを解決した実効 PING 送信間隔と制御状態。
     *  @param[out]     config              実効設定の格納先。失敗時の内容は不定です。
     *  @return         成功時は POTR_OK、引数が NULL の場合は POTR_ERR_INVALID_ARGUMENT、
     *                  設定値が許容範囲にない場合は POTR_ERR_INVALID_CONFIG を返します。
     */
    extern int potr_internal_flow_control_resolve(const potr_service_def *service, const potr_global_config *global,
                                                  potr_role role, const potr_time_setting *effective_health_interval,
                                                  potr_internal_flow_control_config *config);

    /**
     *  @brief          受信側のフロー制御の資源を生成します。
     *  @note           OS の受信バッファーに基づく送出上限を使う受信側 (実効設定の receive_buffer_percent が 0 でない) は、
     *                  受信に使う全経路のソケットから OS の受信バッファーの大きさ (SO_RCVBUF) を取得し、最も小さい値から
     *                  受信バッファーの幅を求めます。取得できなかった場合は、警告を診断出力に記録し、
     *                  このハンドルでは OS の受信バッファーに基づく送出上限を使いません。\n
     *                  再送を行う UDP で送出上限を知らせる受信側 (実効設定の window_limited が 1) は、容量と受信バッファーに
     *                  よらず、window_size から決まる送出上限を使うために資源を生成します。\n
     *                  容量が 0 の TCP の受信側は、状態が「上限なし」の通知を行うために資源を生成します。
     *                  それ以外の構成では何も生成せず、以後の各関数は何もしません。
     *                  UDP では、自局の上限が決まり、経路のソケットを開いた後、受信スレッドと通知スレッドの起動前に呼びます。
     *  @param[in,out]  ctx     実効設定 (flow_control_config) と global.max_payload を設定済みのコンテキスト。
     *  @return         成功時は POTR_OK、ctx が NULL の場合と、送出上限を使う構成で max_payload が 0 の場合は
     *                  POTR_ERR_INVALID_ARGUMENT、
     *                  メモリ確保失敗時は POTR_ERR_OUT_OF_MEMORY、同期資源の生成失敗時は POTR_ERR_UNKNOWN を返します。
     *                  失敗時は生成済みの資源を回収します。
     */
    extern int potr_internal_flow_control_start(potr_context *ctx);

    /**
     *  @brief          受信側のフロー制御の資源を解放します。
     *  @note           受信スレッドと通知スレッドの終了待ち後に呼びます。未生成の場合と ctx が NULL の場合は何もしません。
     *  @param[in,out]  ctx     コンテキスト。
     */
    extern void potr_internal_flow_control_stop(potr_context *ctx);

    /**
     *  @brief          通信記録を理由とする要求のためだけに使う資源の、確保と解放の処理を返します。
     *  @param[in]      ctx コンテキスト。NULL 可。
     *  @return         資源が必要な受信側では処理の組、不要な場合は NULL。
     *                  失敗モードのない取得のため共通結果コードの適用対象外。
     *
     *  必要なのは、multicast と broadcast の受信者のうち、送出上限を使わず、potr_internal_flow_control_start() が
     *  資源を生成しなかったものだけです。potr_internal_flow_control_start() の後に呼び出してください。\n
     *  返した組は、通信記録の recorder を作るときに渡します。
     *  トレースのスレッドが、記録を始める前に資源を確保し、受信スレッドが
     *  potr_internal_flow_control_sync_trace_resource() で受け取ります。
     */
    extern const struct potr_internal_trace_request_resource_ops *
    potr_internal_flow_control_trace_resource_ops(const potr_context *ctx);

    /**
     *  @brief          通信記録のためだけの資源を、記録の開始と停止に合わせて付け外しします。
     *  @param[in,out]  ctx コンテキスト。NULL 可。
     *  @param[in]      now 現在の単調時刻。
     *
     *  記録を始めた後は、recorder が確保した資源を受け取ります。
     *  記録が止まった後は、要求中であれば解除を送出してから、資源を解放します。\n
     *  この資源は、multicast と broadcast の受信スレッドだけが参照します。
     *  通知スレッドの potr_internal_flow_control_release() は、設定の容量が 0 の場合に資源を参照せずに戻ります。
     *
     *  @par            スレッド セーフ
     *  UDP の受信スレッドだけから呼び出してください。
     */
    extern void potr_internal_flow_control_sync_trace_resource(potr_context *ctx, cplat_monotonic_time now);

    /**
     *  @brief          通信記録による抑制の開始と終わりを、相手への要求へ反映します (TCP)。
     *  @param[in,out]  ctx コンテキスト。NULL 可。
     *
     *  potr_internal_flow_control_tick() も同じ反映を行います。TCP の周期処理は、受信を待って時間切れになった時点でだけ動くため、
     *  データが続く間も要求が遅れないよう、フレームを 1 個処理するたびに呼び出します。\n
     *  通信記録を使わないサービスと、抑制の状態が変わっていない場合は、何も送出しません。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    extern void potr_internal_flow_control_sync_trace(potr_context *ctx);

    /**
     *  @brief          通知キューへ登録する DATA を占有量へ加算します。
     *
     *  加算後の占有量が要求のしきい値を超えた場合は、抑制の要求を即時に送出します。
     *  抑制の要求には、その時点の送出上限 (potr_internal_flow_control_on_received() の説明を参照) を載せます。\n
     *  加算すると容量を超える場合は加算せず、その相手を「受信を再開しない」状態にして POTR_ERR_FULL を返します。
     *  呼び出し元は DATA を破棄し、その相手との通信を切断として扱います。\n
     *  容量が 0 の場合 (OS の受信バッファーに基づく送出上限だけを使う場合) は、占有量を数えずに POTR_OK を返します。
     *
     *  @param[in,out]  ctx             コンテキスト。
     *  @param[in]      peer_id         相手のピア識別子 (N:1 モード以外では POTR_PEER_NA)。
     *  @param[in]      session_id      相手のセッション識別子。
     *  @param[in]      session_ts      相手のセッション開始時刻。NULL は許可しません。
     *  @param[in]      size            DATA のデータ長 [byte]。
     *  @return         加算した場合と、フロー制御が無効の場合は POTR_OK、容量を超える場合は POTR_ERR_FULL を返します。
     *
     *  @par            スレッド セーフ
     *  受信スレッドから呼びます。N:1 モードでは、呼び出し元が peers_mutex を保持していること。
     */
    extern int potr_internal_flow_control_admit(potr_context *ctx, potr_peer_id peer_id, uint32_t session_id,
                                                const cplat_utc_time *session_ts, size_t size);

    /**
     *  @brief          コールバックから復帰した DATA を占有量から減算します。
     *
     *  減算後の占有量が解除のしきい値を下回った場合は、解除 (新しい送出上限を載せる) を即時に 1 回送出し、
     *  「受信を再開しない」状態を取り消します。容量が 0 の場合は何もしません。
     *
     *  @param[in,out]  ctx             コンテキスト。
     *  @param[in]      peer_id         通知に付与したピア識別子。
     *  @param[in]      size            DATA のデータ長 [byte]。
     *
     *  @par            スレッド セーフ
     *  通知スレッドから呼びます。呼び出し元はロックを保持しないこと (N:1 モードでは内部で peers_mutex を取得します)。
     */
    extern void potr_internal_flow_control_release(potr_context *ctx, potr_peer_id peer_id, size_t size);

    /**
     *  @brief          受信を終えた位置を反映し、必要な場合に送出上限を送信側へ知らせます。
     *
     *  送出上限は「次に受信する通番 + 許可数」です。許可数は、「占有量による許可数」、「受信バッファーの幅」、
     *  「両端の window_size の小さいほう − 1」のうち最も小さい値です。相手の window_size が分からない間は、許可数を 1 とします。
     *  占有量による許可数は、占有量が「容量 × 要求のしきい値」を超えている場合は 0、
     *  それ以外は (「容量 × 要求のしきい値」 − 占有量) ÷ 1 パケットの大きさ (切り捨て) + 1 です。
     *  1 パケットの大きさは、相手が送る 1 パケットのペイロードの最大長と「そのセッションで受信した DATA パケット 1 個の
     *  展開後の大きさの最大値」の大きいほうを使います (セッションが変わると、展開後の大きさの最大値は 0 に戻ります)。
     *  容量が 0 の受信側は占有量による許可数を、OS の受信バッファーに基づく送出上限を使わない受信側は受信バッファーの幅を、
     *  TCP は window_size による値を使いません。受信バッファーの全体の幅は POTR_FLOW_RECEIVE_BUFFER_WIDTH_MIN 以上とします。
     *  N:1 モードでは、すべてのピアが 1 つのソケットを共有するため、全体の幅を送信中のピア (直近の
     *  要求再送間隔内に DATA または問い合わせを受けたピアの数で割ります (送信中のピアがない場合は 1)。
     *  ピアごとの幅が POTR_FLOW_TURN_WIDTH 以上の場合は全員にその幅で許可し、すでに知らせた送出上限は戻しません。
     *  POTR_FLOW_TURN_WIDTH 未満の場合は順番の許可へ切り替え、全ピアの未使用の許可の合計が全体の幅を
     *  超えない範囲で、1 回の許可を POTR_FLOW_TURN_WIDTH パケットまでとします。\n
     *  容量が 0 の受信側は、下の最初の送出と更新だけを行い、占有量の条件は常に満たすものとして扱います。\n
     *  multicast と broadcast の受信者は、相手を採用した後の最初の更新だけを、1 個から許可数の半分までの乱数で決めた位置で
     *  送出します。受信者の全員が同じ番号で更新を送ると、送信者の受信バッファーに通知が集中するためです。
     *  2 回目以降は、ほかの通信種別と同じ位置で送出します。\n
     *  次の時点でフロー制御パケットを送出します。
     *  - 相手にまだ送出上限を知らせていない場合 (相手を新しい通信として採用した後、または次に受信する通番が
     *    前回知らせた時点より前へ戻った後)。状態の値は、要求中なら抑制の要求、それ以外は解除とします。
     *    送出できない間 (証明書方式でハンドシェイクが完了していない間など) は、
     *    potr_internal_flow_control_tick() が周期ごとに送出し直します。
     *  - data_packet が非 0 で、要求なしの状態の場合:
     *    - 相手が送出上限まで送り終えた時点で、占有量が解除のしきい値以上であれば、抑制の要求を送出して要求中へ遷移します。
     *      解除のしきい値を下回っていれば、送出上限の更新 (状態の値は解除) を送出します。
     *      相手が上限で止まっている間に、受信側が何も送出しない状態を作らないためです。
     *    - 前回知らせた範囲 (前回の送出の時点の「次に受信する通番」から送出上限まで) の半分以上を受信し、
     *      占有量が解除のしきい値を下回っていれば、送出上限の更新を送出します。
     *
     *  再送を行う UDP では、送出上限とともに、次に受信する通番と、受け取り始めの番号
     *  (potr_internal_flow_control_on_receive_start()) を知らせます。
     *
     *  状態の遷移とパケットの送出は、相手ごとの排他の下で一組として行います。\n
     *  フロー制御が無効の場合と、容量超過で受信を再開しない状態の相手には、何もしません。
     *
     *  @param[in,out]  ctx             コンテキスト。
     *  @param[in]      peer_id         相手のピア識別子 (N:1 モード以外では POTR_PEER_NA)。
     *  @param[in]      session_id      相手のセッション識別子。
     *  @param[in]      session_ts      相手のセッション開始時刻。NULL は許可しません。
     *  @param[in]      next_seq        順序どおりに受信を終えた DATA パケットの次の通番 (次に受信する通番)。
     *  @param[in]      data_packet     順序どおりに受信した DATA パケット (フラグメントの途中のパケットを含む) を
     *                                  1 個処理した直後の呼び出しでは非 0。PING の受理など、受信の位置を
     *                                  知らせるだけの呼び出しでは 0 とし、最初の送出だけを行います。
     *  @param[in]      expanded_size   data_packet が非 0 の場合に、その DATA パケット 1 個の展開後の大きさ [byte]
     *                                  (非圧縮または中間フラグメントなどで、相手が送る 1 パケットのペイロードの最大長
     *                                  以下の場合は 0 でも可)。
     *                                  data_packet が 0 の場合は無視します。
     *
     *  @par            スレッド セーフ
     *  受信スレッド (TCP では tcp_recv_mutex を保持した受信スレッド) から呼びます。
     *  N:1 モードでは、呼び出し元が peers_mutex を保持していること。
     */
    extern void potr_internal_flow_control_on_received(potr_context *ctx, potr_peer_id peer_id, uint32_t session_id,
                                                       const cplat_utc_time *session_ts, uint32_t next_seq,
                                                       int data_packet, size_t expanded_size);

    /**
     *  @brief          再送周期が経過した抑制の要求を再送し、まだ知らせていない送出上限を送出し直します。
     *
     *  N:1 モードでは、占有量が 0 になり、ピアが解放された相手の記録も解放します。また、直近の
     *  要求再送間隔内に DATA も問い合わせもないピアを送信中のピアの数から外し、
     *  順番の許可で枠が空いた場合は待っているピアへ許可を送出します。
     *
     *  @param[in,out]  ctx     コンテキスト。
     *  @param[in]      now     現在の単調増加時刻。
     *
     *  @par            スレッド セーフ
     *  受信スレッドの周期処理から呼びます。呼び出し元はロックを保持しないこと
     *  (N:1 モードでは内部で peers_mutex を取得します)。
     */
    extern void potr_internal_flow_control_tick(potr_context *ctx, cplat_monotonic_time now);

    /**
     *  @brief          N:1 モードでピアが解放されたことを受信側のフロー制御へ反映します。
     *
     *  解放されたピアが送信中のピアに数えられていれば数から外します。順番の許可で許可を持っていたピアが
     *  解放された場合は、空いた枠を待っている次のピアへ割り当てます。占有量が 0 で再開拒否中でない記録は
     *  その場で解放します。\n
     *  フロー制御が無効の場合、N:1 モード以外の場合、および ctx が NULL の場合は何もしません。
     *
     *  @param[in,out]  ctx     コンテキスト。
     *  @param[in]      peer_id 解放されたピアの識別子。
     *
     *  @par            スレッド セーフ
     *  呼び出し元が peers_mutex を保持し、fc->mutex を保持していないこと (内部で fc->mutex を取得します)。
     */
    extern void potr_internal_flow_control_on_peer_freed(potr_context *ctx, potr_peer_id peer_id);

    /**
     *  @brief          相手が知らせた「自局の上限」の変化を、許可数の計算に反映します。
     *
     *  占有量による許可数で使う 1 パケットの大きさと、受信バッファーの幅を求め直します。
     *  N:1 モードの幅は、接続中のピアの値のうち最大のもので求めます。\n
     *  すでに知らせた送出上限は変えません。求め直した値は、次に知らせる送出上限から使います。
     *
     *  @param[in,out]  ctx     コンテキスト。NULL の場合と、フロー制御の資源がない場合は何もしません。
     *  @param[in]      peer    N:1 モードでは、値が変わったピア。それ以外は NULL。
     *
     *  @par            スレッド セーフ
     *  受信スレッド (TCP では tcp_recv_mutex を保持した受信スレッド) から呼びます。
     *  N:1 モードでは、呼び出し元が peers_mutex を保持していること。
     */
    extern void potr_internal_flow_control_on_payload_limit(potr_context *ctx,
                                                            const struct potr_internal_peer_context *peer);

    /**
     *  @brief          相手から受けた window_size を、許可数の計算に反映します。
     *
     *  許可数は、両端の window_size の小さいほうから 1 を引いた数を超えません。相手の値が分からない間は 1 とします。\n
     *  同じセッションの 2 回目以降の呼び出しは、何も変えません。
     *
     *  @param[in,out]  ctx             コンテキスト。NULL の場合と、window_size による制限を使わない場合は何もしません。
     *  @param[in]      peer_id         相手のピア識別子 (N:1 モード以外では POTR_PEER_NA)。
     *  @param[in]      session_id      相手のセッション識別子。
     *  @param[in]      session_ts      相手のセッション開始時刻。NULL は許可しません。
     *  @param[in]      window_size     相手の window_size (検査済みの値)。
     *
     *  @par            スレッド セーフ
     *  受信スレッドから呼びます。N:1 モードでは、呼び出し元が peers_mutex を保持していること。
     */
    extern void potr_internal_flow_control_on_window_size(potr_context *ctx, potr_peer_id peer_id, uint32_t session_id,
                                                          const cplat_utc_time *session_ts, uint32_t window_size);

    /**
     *  @brief          相手の DATA を受け取り始めたこと、または受け取り直したことを反映します。
     *
     *  受け取り始めの番号は、送出上限の通知に載せ、送信側が「届いていないと分かった番号」を判定するために使います。\n
     *  受け取り始めの番号、または「途中のデータを利用者へ渡せなかった」印が変わった場合は、送出上限をまだ知らせていない状態へ戻し、
     *  次の契機で知らせ直します。
     *
     *  @param[in,out]  ctx             コンテキスト。NULL の場合と、window_size による制限を使わない場合は何もしません。
     *  @param[in]      peer_id         相手のピア識別子 (N:1 モード以外では POTR_PEER_NA)。
     *  @param[in]      start           採用したセッションの受け取り始めの番号。NULL は許可しません。
     *  @param[in]      next_seq        受信ウィンドウで次に受信する通番。
     *
     *  @par            スレッド セーフ
     *  受信スレッドから呼びます。N:1 モードでは、呼び出し元が peers_mutex を保持していること。
     */
    extern void potr_internal_flow_control_on_receive_start(potr_context *ctx, potr_peer_id peer_id,
                                                            const potr_internal_receive_start *start,
                                                            uint32_t next_seq);

    /**
     *  @brief          相手からの受信を再開しない状態かどうかを返します。
     *
     *  容量超過で切断した相手は、占有量が解除のしきい値を下回るまで、新しい通信として採用しません。
     *  切断と接続の通知が繰り返されることを避けるためです。
     *
     *  N:1 モードでは、ピア識別子またはセッション識別子が一致する相手を対象にします。
     *  ピアが監視のタイムアウトで解放された後に、同じセッションが新しいピアとして登録されることを防ぐためです。
     *
     *  @param[in,out]  ctx             コンテキスト。
     *  @param[in]      peer_id         相手のピア識別子 (N:1 モード以外と未登録の相手では POTR_PEER_NA)。
     *  @param[in]      session_id      相手のセッション識別子 (N:1 モードの照合に使用)。
     *  @param[in]      session_ts      相手のセッション開始時刻 (N:1 モードの照合に使用)。NULL は許可しません。
     *  @return         受信を再開しない状態の場合は 1、それ以外とフロー制御が無効の場合は 0 を返します。
     *                  失敗モードのない述語のため共通結果コードの適用対象外。
     *
     *  @par            スレッド セーフ
     *  任意のスレッドから呼べます。
     */
    extern int potr_internal_flow_control_refused(potr_context *ctx, potr_peer_id peer_id, uint32_t session_id,
                                                  const cplat_utc_time *session_ts);

    /**
     *  @brief          相手から受信したフロー制御パケットを処理します。
     *
     *  双方向 UDP と TCP、片方向 UDP の受信者 (問い合わせ) で使います。\n
     *  状態が問い合わせ (POTR_FLOW_CONTROL_STATE_QUERY) のパケットは、採用している相手のセッションからのもので、
     *  自局へのもの (potr_internal_flow_control_query_is_addressed()) だけを受理し、
     *  その時点の状態 (抑制の要求中は抑制の要求、そうでなければ解除) と送出上限をフロー制御パケットで 1 回送出します。\n
     *  状態が上限なし (POTR_FLOW_CONTROL_STATE_UNLIMITED) のパケット (TCP だけで使う) では、送出上限だけを解除し、
     *  送信スレッドへ通知します。有効な抑制の要求は取り消しません。\n
     *  抑制の要求では、期限を「現在時刻 + 有効期限」へ更新して理由を保持し、解除では要求なしと理由なしへ戻します。
     *  どちらも、その相手の送出上限を上書きし、受けた時刻を記録します。ただし、送出上限を運ばない印
     *  (POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT) が立っている場合は、送出上限も受けた時刻も変えません。
     *  N:1 モードでは、要求または送出上限を保持しているピアの数 (potr_context::flow_tracked_peers) へ反映します。
     *  そのうえで、送信スレッドへ通知します。\n
     *  形式が不正なパケットと、現在時刻を取得できない場合は無視します。\n
     *  片方向 UDP の送信者は、受信者の管理表 (potr_internal_receiver_accept()) で期限と送出上限を管理します。
     *
     *  @param[in,out]  ctx     コンテキスト。
     *  @param[in,out]  peer    N:1 モードの相手のピア。それ以外では NULL。
     *  @param[in]      pkt     開封済みのフロー制御パケット。呼び出し元が、追跡中の相手セッションのものであることを確認すること。
     *
     *  @par            スレッド セーフ
     *  受信スレッドから呼びます。N:1 モードでは、呼び出し元が peers_mutex を保持していること。
     */
    extern void potr_internal_flow_control_on_packet(potr_context *ctx, struct potr_internal_peer_context *peer,
                                                     const potr_packet *pkt);

    /**
     *  @brief          UDP の送信側が相手へ「問い合わせ」のフロー制御パケットを 1 回送出します。
     *
     *  次に割り当てる DATA の通番と、自局の window_size を載せます。受信側は、その時点の状態と送出上限を返し、
     *  まだ受け取っていない番号があれば再送を求めます。\n
     *  multicast、broadcast では potr_internal_flow_control_send_receiver_query() を使います。
     *  multicast、broadcast、TCP、RAW 系では何もしません。
     *
     *  @param[in,out]  ctx     コンテキスト。
     *  @param[in,out]  peer    N:1 モードの相手のピア。それ以外では NULL。
     *
     *  @par            スレッド セーフ
     *  N:1 モードでは、呼び出し元が peers_mutex を保持していること。内部で send_window_mutex を取得します。
     */
    extern void potr_internal_flow_control_send_query(potr_context *ctx, struct potr_internal_peer_context *peer);

    /**
     *  @brief          multicast と broadcast の送信者が、指定した受信者へ「問い合わせ」を送出します。
     *
     *  DATA と同じ宛先へ、応答を求める受信者の識別子を載せて送ります。1 パケットに載せきれない場合は、
     *  先頭から順に、複数のパケットに分けます。\n
     *  multicast と broadcast の送信者以外と、count が 0 の場合は何もしません。
     *
     *  @param[in,out]  ctx         コンテキスト。
     *  @param[in]      receivers   応答を求める受信者の識別子。service_id は使いません。count が 0 でなければ NULL は許可しません。
     *  @param[in]      count       受信者の数。
     *
     *  @par            スレッド セーフ
     *  呼び出し元は send_window_mutex、callback_mutex を保持しないこと。内部で send_window_mutex を取得します。
     */
    extern void potr_internal_flow_control_send_receiver_query(potr_context *ctx,
                                                               const potr_internal_packet_session_hdr *receivers,
                                                               size_t count);

    /**
     *  @brief          1 個の問い合わせに載せられる受信者の数を返します。
     *  @param[in]      ctx コンテキスト。NULL は許可しません。
     *  @return         POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX と、1 パケットに収まる数の小さいほう (1 以上)。
     *                  失敗モードのない計算のため共通結果コードの適用対象外。
     */
    extern size_t potr_internal_flow_control_query_capacity(const potr_context *ctx);

    /**
     *  @brief          問い合わせが、自局に応答を求めるものかを返します。
     *  @param[in]      ctx コンテキスト。NULL は許可しません。
     *  @param[in]      pkt 形式の検査 (flow_control_is_well_formed()) を終えた問い合わせ。NULL は許可しません。
     *  @return         1 対 1 と N 対 1 では常に 1。multicast と broadcast では、自局の識別子が載っている場合だけ 1。
     *                  失敗モードのない述語のため共通結果コードの適用対象外。
     */
    extern int potr_internal_flow_control_query_is_addressed(const potr_context *ctx, const potr_packet *pkt);

    /**
     *  @brief          双方向 UDP (1:1 および N:1) で相手から何らかのパケットを受けたことを記録します。
     *
     *  最後にパケットを受けた時刻を更新します。状態が「相手なし」(POTR_FLOW_SEND_LIMIT_NO_PEER) の場合は、
     *  その時点で次に割り当てる通番を基準とする「未通知」へ戻し、問い合わせを 1 回送出します
     *  (ただし、受けたパケット自体が問い合わせ以外のフロー制御パケット、または送出上限を相乗りした DATA パケットの場合は、
     *  問い合わせを重ねません。送出上限を運ばない印が立っているフロー制御パケットは、送出上限を知らせないため、
     *  ほかのパケットと同じく未通知へ戻します)。\n
     *  受けたパケットが POTR_FLAG_DATA と POTR_FLAG_SEND_LIMIT の両方を持つ DATA パケットの場合は、
     *  ack_num に載っている送出上限が保持している値より先へ進んでいる場合 (または「未通知」「相手なし」の場合) だけ
     *  送出上限を更新し、受けた時刻を記録して送信スレッドへ通知します。「上限なし」の場合は更新しません。
     *  POTR_FLAG_SEND_LIMIT が立っていない DATA の ack_num は無視します。
     *
     *  @param[in,out]  ctx     コンテキスト。
     *  @param[in,out]  peer    N:1 モードの相手のピア。それ以外では NULL。
     *  @param[in]      pkt     受信したパケット。呼び出し元が、採用している相手のセッションのものであることを確認すること。
     *
     *  @par            スレッド セーフ
     *  受信スレッドから呼びます。N:1 モードでは、呼び出し元が peers_mutex を保持していること。
     */
    extern void potr_internal_flow_control_on_peer_packet(potr_context *ctx, struct potr_internal_peer_context *peer,
                                                          const potr_packet *pkt);

    /**
     *  @brief          逆方向の DATA パケットへ相乗りする送出上限を取得します。
     *
     *  unicast_bidir と unicast_bidir_n1 で、送出上限を使う側 (容量が 0 でない、または OS の受信バッファーに基づく
     *  送出上限を使う) が DATA を送出するときに呼びます。\n
     *  送出上限をまだ計算していない場合 (相手からまだ通番を受け取っていない場合)、容量超過で受信を再開しない状態の場合、
     *  送出上限を使わない場合、および対象外の通信種別では 0 を返し、*send_limit に 0 を格納します。\n
     *  取得した上限は送出結果が確定するまで予約します。送出後は成功・失敗にかかわらず
     *  potr_internal_flow_control_piggyback_complete() を呼び、成功した場合に「前回知らせた範囲」を更新します。
     *  DATA で知らせた分は、更新のフロー制御パケットを送出しません。
     *  抑制の要求と解除の送出には影響しません。
     *
     *  @param[in,out]  ctx         コンテキスト。
     *  @param[in]      peer_id     相手のピア識別子 (N:1 モード以外では POTR_PEER_NA)。
     *  @param[out]     send_limit  送出上限の格納先。送出上限を載せない場合は 0 を格納します。NULL は許可しません。
     *  @return         送出上限を載せる場合は 1、載せない場合と引数が NULL の場合は 0。
     *                  失敗モードのない述語のため共通結果コードの適用対象外。
     *
     *  @par            スレッド セーフ
     *  送信スレッドから呼びます。ロック順は peers_mutex -> send_window_mutex (または peer->send_window_mutex)
     *  -> fc->mutex とします (N:1 モードでは呼び出し元が peers_mutex を保持していること)。
     *  相乗りしない通信種別と送出上限を使わない構成では、fc->mutex を取得せずに 0 を返します。
     */
    extern int potr_internal_flow_control_piggyback_limit(potr_context *ctx, potr_peer_id peer_id,
                                                          uint32_t *send_limit);

    /**
     *  @brief          DATA に相乗りした送出上限の予約を解き、送出に成功した場合は通知を記録します。
     *
     *  取得した送出上限に対し、送出の成否にかかわらず 1 回呼びます。同値の再通知は有効期限を延長しません。
     *  @param[in,out]  ctx         有効なコンテキスト。NULL は許容しません。
     *  @param[in]      peer_id     ピア識別子。N:1 以外では POTR_PEER_NA。
     *  @param[in]      send_limit  相乗りするために取得した送出上限。
     *  @param[in]      sent        1 経路以上で送出に成功した場合は 1、それ以外は 0。
     *  @par            スレッド セーフ
     *  送信スレッドから呼びます。N:1 では peers_mutex を保持します。内部で fc->mutex を取得します。
     */
    extern void potr_internal_flow_control_piggyback_complete(potr_context *ctx, potr_peer_id peer_id,
                                                              uint32_t send_limit, int sent);

    /**
     *  @brief          受信報告に載せる、その時点の自身の送出上限と許可数の上限を返します。
     *
     *  unicast、multicast、broadcast の受信者は、受信報告の seq_num に許可数の上限、ack_num に送出上限を載せます。
     *  許可数の上限は、「受信バッファーの幅」(OS の受信バッファーに基づく送出上限を使う場合)、
     *  「容量から決まる最大の許可数」(容量を設定している場合、占有量が 0 のときの占有量による許可数)、
     *  「両端の window_size の小さいほう − 1」のうち最も小さい値です。送出上限がある場合は必ず 1 以上になります。\n
     *  送信者は、通知のフロー制御パケットを失った場合に、受信報告の送出上限で追い付きます。\n
     *  送出上限がないのは、送出上限を使わない受信側 (資源が未生成)、送信者をまだ採用していない
     *  受信側 (次に受信する通番を受け取っていない)、容量超過で受信を再開しない状態の受信側です。
     *
     *  @param[in,out]  ctx             コンテキスト。
     *  @param[out]     send_limit      送出上限の格納先。送出上限がない場合は 0 を格納します。NULL は許可しません。
     *  @param[out]     max_allowance   許可数の上限の格納先。送出上限がある場合は 1 以上、ない場合は 0 を格納します。
     *                                  NULL は許可しません。
     *  @return         送出上限がある場合は 1、ない場合と引数が NULL の場合は 0。失敗モードのない述語のため
     *                  共通結果コードの適用対象外。
     *
     *  @par            スレッド セーフ
     *  受信スレッドから呼びます。呼び出し元はロックを保持しないこと。
     */
    extern int potr_internal_flow_control_report_limit(potr_context *ctx, uint32_t *send_limit,
                                                       uint32_t *max_allowance);

    /**
     *  @brief          送信側が、相手が「止める状態」であるために新しい DATA の送出を止めるべきかを返します。
     *
     *  相手が「止める状態」であるとは、有効な (期限内の) 抑制の要求があるか、受けた送出上限に達している
     *  (次に割り当てる DATA の通番が送出上限以上である) ことです。片方向 UDP の multicast と broadcast は、
     *  「止める状態」の受信者を potr_internal_receiver_flow_suppressed() の条件で数えます。\n
     *  UDP では、送出上限で止まっている間、問い合わせを送出します (間隔は初回後から 2 倍ずつ、上限は要求再送間隔)。
     *  multicast と broadcast では、止めている受信者を、送出上限が手前のものから順に載せます。\n
     *  送出上限に達した時点から有効期限が経過しても次のフロー制御パケットが届かない場合は、送出上限を破棄して再開します。
     *  相手を切断と判定した場合は、その相手の要求と送出上限を取り消します。\n
     *  N:1 モード以外で使います。UDP では、close の開始後も同じ判定を行います。TCP では、close の開始後は抑制しません。
     *
     *  @param[in,out]  ctx         コンテキスト。
     *  @param[in]      now         現在の単調増加時刻。
     *  @param[out]     wait         抑制する場合に、次に判定し直すまでの待機の上限の格納先。NULL は許可しません。
     *  @param[out]     allowance   抑制しない場合に、送出上限に達するまでに送出できる DATA のパケット数の格納先。
     *                              multicast と broadcast では、待つ対象の受信者の全員のうち最も小さい値です。
     *                              送出上限を保持していない場合は UINT32_MAX を格納します。NULL は許可しません。
     *  @return         抑制する場合は 1、しない場合は 0。失敗モードのない述語のため共通結果コードの適用対象外。
     *
     *  @par            スレッド セーフ
     *  送信スレッドから呼びます。呼び出し元はロックを保持しないこと
     *  (内部で send_window_mutex と callback_mutex を順に、重ねずに取得します)。
     */
    extern int potr_internal_flow_control_suppressed(potr_context *ctx, cplat_monotonic_time now, cplat_timespan *wait,
                                                     uint32_t *allowance);

    /**
     *  @brief          N:1 モードのピアが「止める状態」(有効な抑制の要求がある、または送出上限に達している) かを返します。
     *
     *  送出上限に達した時点から有効期限が経過しても次のフロー制御パケットが届かない場合は、送出上限を破棄します。
     *  期限が経過した要求は、要求なしへ戻します。\n
     *  切断と判定したピアは、要求と送出上限を取り消して 0 を返します。
     *  要求と送出上限の変化は、要求または送出上限を保持しているピアの数 (potr_context::flow_tracked_peers) へ反映します。\n
     *  close の開始後も、同じ判定を行います。存在しないピアは 0 を返します。
     *
     *  @param[in,out]  ctx         コンテキスト。
     *  @param[in]      peer_id     ピア識別子。
     *  @param[in]      now          現在の単調増加時刻。
     *  @param[out]     deferred    送信スレッドが保留している、このピア宛のエントリ数の格納先。NULL は許可しません。
     *  @param[out]     allowance   送出上限に達するまでに送出できる DATA のパケット数の格納先。NULL 可。
     *                              送出上限を保持していない場合、抑制する場合、存在しないピアでは UINT32_MAX を格納します。
     *  @return         抑制する場合は 1、しない場合は 0。失敗モードのない述語のため共通結果コードの適用対象外。
     *
     *  送信スレッドは、同じピア宛ての外側パケットをまとめて送る数を allowance 以下に抑えます。\n
     *  ロックを取得せずに送出できると判定する記録 (potr_context::flow_peer_ready) は、残りの数を持たないため、
     *  allowance を求める場合は使わず、ロックの下で判定します。
     *
     *  @par            スレッド セーフ
     *  任意のスレッドから呼べます。内部で peers_mutex、ピアの send_window_mutex の順に取得するため、
     *  呼び出し元はどちらも保持しないこと。
     */
    extern int potr_internal_flow_control_peer_state(potr_context *ctx, potr_peer_id peer_id, cplat_monotonic_time now,
                                                     int *deferred, uint32_t *allowance);

    /**
     *  @brief          N:1 モードで、指定したピアがほかのピアへの送信を妨げた時点を記録します。
     *
     *  全ピア宛 (POTR_PEER_ALL) の送信が、そのピアが止める状態であるために受け付けられなかった、
     *  または待たされたときに呼びます。すでに妨げが記録されている場合は上書きしません。\n
     *  記録だけを行い、ピアの切断は行いません。
     *
     *  @param[in,out]  ctx     コンテキスト。
     *  @param[in]      peer_id 妨げたピアの識別子。
     *  @param[in]      now     妨げが起きた時刻。
     *
     *  @par            スレッド セーフ
     *  送信要求を受け付けたスレッドから呼びます。内部で peers_mutex を取得するため、呼び出し元は保持しないこと。
     */
    extern void potr_internal_flow_control_peer_mark_blocking(potr_context *ctx, potr_peer_id peer_id,
                                                              cplat_monotonic_time now);

    /**
     *  @brief          N:1 モードで、保留エントリがある状態で送信キューが満杯になった最初の時刻を記録します。
     *
     *  送信キューが満杯で、いずれかのピア宛のエントリが送信キューに保留されている状態で、
     *  送信要求が受け付けられなかった、または待たされたときに呼びます。\n
     *  ピア ロックの下で最初の満杯時刻を記録し、全ピアの走査と切断は行いません。
     *  記録された時刻は、周期処理 (potr_internal_flow_control_collect_slow_peers_locked()) が
     *  保留エントリを持つ止める状態のピアへ反映します。
     *
     *  @param[in,out]  ctx コンテキスト。
     *  @param[in]      now 満杯を観測した単調増加時刻 (未設定は無視)。
     *
     *  @par            スレッド セーフ
     *  任意のスレッドから呼べます。peers_mutex を取得します。
     */
    extern void potr_internal_flow_control_note_queue_full(potr_context *ctx,
                                                           potr_internal_optional_monotonic_time now);

    /**
     *  @brief          N:1 モードで、全体を妨げている遅いピアの積算を更新し、切断対象のピアを収集します。
     *
     *  妨げが記録されているピア、または保留エントリがある状態でキュー満杯が記録されたピアについて、
     *  止める状態 (potr_internal_flow_control_peer_state() と同じ判定) である時間を積算します。
     *  止める状態でない間は経過時間を減算し、積算が 0 に戻った時点で妨げの記録を消します。\n
     *  有効な要求の理由が通信記録だけのピアは、送出上限に達していても積算を据え置き (加算も減算もしない)、
     *  次に述べるピアの数に含めず、切断対象にもしません (flow_stall_classify())。\n
     *  同時に止める状態にあるピアの数が flow_excluded_limit() (接続中のピア数に対する上限) を
     *  超えている間は切断対象にせず、止める状態のピアの積算も経過時間だけ減算します。\n
     *  上限以下であれば、積算が猶予時間に達している妨げ中のピアを out_peers へ格納します。\n
     *  妨げが記録されているピアがなく、キュー満杯の記録もない場合は、全ピアを走査せず即座に 0 を返します。
     *
     *  @param[in,out]  ctx             コンテキスト。
     *  @param[in]      now             現在の単調増加時刻。
     *  @param[out]     out_peers       切断対象のピア識別子の格納先。NULL は許可しません (max_out が 0 でない場合)。
     *  @param[out]     out_accum       各切断対象の積算時間の格納先。不要なら NULL 可。
     *  @param[in]      max_out         out_peers に格納できる最大件数。
     *  @param[out]     next_check      妨げ中のピアが残っている場合の、次の判定予定時刻の格納先。
     *                                  該当がない場合は未設定。不要なら NULL 可。
     *  @return         out_peers へ格納した切断対象の件数。件数を返す値関数のため共通結果コードの適用対象外。
     *
     *  @par            スレッド セーフ
     *  受信スレッドの周期処理から呼びます。呼び出し元が peers_mutex を保持していること。
     */
    extern size_t potr_internal_flow_control_collect_slow_peers_locked(
        potr_context *ctx, cplat_monotonic_time now, potr_peer_id *out_peers, cplat_timespan *out_accum, size_t max_out,
        potr_internal_optional_monotonic_time *next_check);

    /**
     *  @brief          N:1 モードで全体を妨げている遅いピアとして切断したセッションを記録します。
     *
     *  記録したセッションからのパケットは、切断時刻から猶予時間 ×
     *  POTR_FLOW_UNEXCLUDE_GRACE_MULTIPLIER の間、受け入れを拒否します。\n
     *  記録の表 (POTR_FLOW_SLOW_PEER_REJECT_MAX 件) が満杯の場合は、期限切れの記録を消したうえで、
     *  なお空きがなければ最も古い記録を上書きします。同じセッションがすでに記録されている場合は上書きします。\n
     *  ヘルス チェックのタイムアウト、FIN、REJECT による切断からは呼び出しません。
     *
     *  @param[in,out]  ctx         コンテキスト。
     *  @param[in]      session_id  切断したピアのセッション識別子。
     *  @param[in]      session_ts  切断したピアのセッション開始時刻。NULL は許可しません。
     *  @param[in]      now         切断した単調増加時刻。
     *
     *  @par            スレッド セーフ
     *  呼び出し元が peers_mutex を保持していること。失敗モードのない記録のため共通結果コードの適用対象外。
     */
    extern void potr_internal_flow_control_slow_peer_record_locked(potr_context *ctx, uint32_t session_id,
                                                                   const cplat_utc_time *session_ts,
                                                                   cplat_monotonic_time now);

    /**
     *  @brief          未知のピアのセッションが、遅いピアとして切断された後の受け入れ拒否期間内かを判定します。
     *
     *  ピア検索で見つからなかったパケットに対して、新しいピアを生成しうる経路の手前で呼び出します。\n
     *  受け入れ拒否期間 (猶予時間 × POTR_FLOW_UNEXCLUDE_GRACE_MULTIPLIER) が過ぎた記録は、照合の時点で消去します。\n
     *  期間内に一致した場合は、そのセッションの最初の 1 回だけ INFO へ診断出力し、1 を返します。
     *
     *  @param[in,out]  ctx         コンテキスト。
     *  @param[in]      session_id  パケットのセッション識別子。
     *  @param[in]      session_ts  パケットのセッション開始時刻。NULL は許可しません。
     *  @param[in]      now         現在の単調増加時刻。
     *  @return         受け入れを拒否する期間内であれば 1、そうでなければ 0。失敗モードのない述語のため
     *                  共通結果コードの適用対象外。
     *
     *  @par            スレッド セーフ
     *  呼び出し元が peers_mutex を保持していること。
     */
    extern int potr_internal_flow_control_slow_peer_rejected_locked(potr_context *ctx, uint32_t session_id,
                                                                    const cplat_utc_time *session_ts,
                                                                    cplat_monotonic_time now);
#ifdef __cplusplus
}
#endif
#endif /* POTR_FLOW_CONTROL_H */
