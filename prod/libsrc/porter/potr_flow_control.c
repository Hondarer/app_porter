/**
 *******************************************************************************
 *  @file           potr_flow_control.c
 *  @brief          受信側の通知キューの占有量に基づくフロー制御を管理します。
 *******************************************************************************
 */
#include <string.h>
#include <stdint.h>
#include <inttypes.h>
#include <cplat/crt/stdlib.h>
#include <cplat/crypto/random.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/socket.h>
#include <cplat/sync/sync.h>
#include <porter/porter_result.h>
#include <porter/porter_const.h>
#include <porter/potr_context.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/trace/trace_point.h>
#include <porter/trace/trace_recorder.h>
#include <porter/potr_flow_control.h>
#include <porter/potr_peer_table.h>
#include <porter/infra/potr_trace.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/protocol/receiver_report.h>

/** フロー制御パケットのワイヤー長の上限 [byte] (ヘッダー、状態、送出上限、理由、認証タグ)。 */
#define FLOW_CONTROL_WIRE_SIZE (POTR_PACKET_HEADER_SIZE + POTR_FLOW_CONTROL_PAYLOAD_SIZE + POTR_CRYPTO_TAG_SIZE)

static_assert(FLOW_CONTROL_WIRE_SIZE <= POTR_PACKET_HEADER_SIZE + POTR_MAX_PAYLOAD + POTR_CRYPTO_TAG_SIZE,
              "porter: FLOW_CONTROL_WIRE_SIZE exceeds the maximum wire size");
static_assert(POTR_DEFAULT_FLOW_CONTROL_SUPPRESS_PERCENT <= POTR_PERCENT_MAX &&
                  POTR_DEFAULT_FLOW_CONTROL_RESUME_PERCENT <= POTR_PERCENT_MAX &&
                  POTR_DEFAULT_FLOW_CONTROL_EXCLUDED_RECEIVER_PERCENT <= POTR_PERCENT_MAX &&
                  POTR_DEFAULT_FLOW_CONTROL_RECEIVE_BUFFER_PERCENT <= POTR_PERCENT_MAX,
              "porter: default flow control percent out of range");
static_assert(POTR_DEFAULT_FLOW_CONTROL_GRACE_MS >= 1U, "porter: default grace_ms must be positive");
static_assert(POTR_DEFAULT_FLOW_CONTROL_RESUME_PERCENT < POTR_DEFAULT_FLOW_CONTROL_SUPPRESS_PERCENT,
              "porter: default resume percent must be below suppress percent");

/** 受信者を指定する問い合わせのワイヤー長の上限 [byte] (ヘッダー、受信者の識別子の一覧、認証タグ)。 */
#define FLOW_CONTROL_RECEIVER_QUERY_WIRE_SIZE \
    (POTR_PACKET_HEADER_SIZE + POTR_FLOW_CONTROL_QUERY_PAYLOAD_MAX + POTR_CRYPTO_TAG_SIZE)

/** 拒否記録の保持数の下限。除外上限が 0 の場合も、呼び出し済みの記録を 1 件は保持する。 */
#define FLOW_SLOW_PEER_RETAIN_MIN 1U

static_assert(FLOW_SLOW_PEER_RETAIN_MIN >= 1U && FLOW_SLOW_PEER_RETAIN_MIN <= POTR_FLOW_SLOW_PEER_REJECT_MAX,
              "porter: slow peer retention minimum must fit in the table");

/**
 *  相手ごとの占有量と、抑制の要求の状態。
 *  N:1 モードのピアが切断されて解放された後も、そのピアの通知がすべて消費されるまで保持する。
 */
typedef struct flow_account
{
    struct flow_account *next; /**< 次の相手 (N:1 モードのみ)。 */
    uint64_t occupancy;        /**< コールバックから復帰していない DATA のバイト数。 */
    uint64_t max_packet_size;  /**< 現在のセッションで受信した DATA パケット 1 個の展開後の大きさの最大値 [byte]。 */
    uint64_t packet_payload; /**< 相手が送る 1 パケットのペイロードの最大長 [byte]。占有量による許可数の計算に使う。 */
    potr_internal_optional_monotonic_time
        next_request_at; /**< 抑制の要求を次に再送する時刻。要求中の間だけ有効。未設定はすぐ再送する。 */
    potr_internal_optional_monotonic_time last_data_at; /**< 相手から最後に DATA を受理した時刻。未設定は未受理。 */
    potr_internal_optional_monotonic_time
        last_limit_advance_at; /**< 送出上限を進める通知の送出に最後に成功した時刻。未設定は未記録。 */
    potr_internal_optional_monotonic_time
        last_active_at;        /**< 相手から最後に DATA または問い合わせを受理した時刻。未設定は未受理。 */
    uint64_t last_grant_seq;   /**< 最後に許可数 1 以上の送出上限を知らせた順序番号。0 = 一度も許可を受けていない。 */
    uint64_t last_try_epoch;   /**< 順番の許可の走査で送出を試した世代番号。同一走査での再試行を防ぐ。 */
    cplat_utc_time session_ts; /**< 相手のセッション開始時刻。 */
    uint32_t session_id;       /**< 相手のセッション識別子。 */
    uint32_t _pad_peer_id;     /**< 8 [byte] アラインメント用の明示パディングです。 */
    potr_peer_id peer_id;      /**< 相手のピア識別子 (N:1 モード以外では POTR_PEER_NA)。 */
    int capacity_requesting;   /**< 容量を理由に抑制を要求中か (1: 要求中, 0: 要求なし)。 */
    int refused;               /**< 容量超過で切断し、受信を再開しない状態か (1: 再開しない)。 */
    uint32_t next_seq;         /**< 次に受信する通番。has_next_seq が 1 の間だけ有効。 */
    uint32_t
        notified_base; /**< 前回フロー制御パケットまたは DATA 相乗りで送出上限を知らせた時点の「次に受信する通番」。notified が 1 の間だけ有効。 */
    uint32_t
        notified_limit; /**< 前回送出した送出上限 (フロー制御パケットと DATA 相乗りの両方を含む)。notified が 1 の間だけ有効。 */
    int has_next_seq;        /**< 次に受信する通番を受け取ったか (1: 受け取った)。 */
    int notified;            /**< 現在の通信で、相手へ送出上限を知らせたか (1: 知らせた)。 */
    uint32_t reserved_limit; /**< 送出準備中の DATA に相乗りする送出上限。reserved が 1 の間だけ有効。 */
    int reserved;            /**< 相乗りする上限を送出結果が確定するまで合計に予約しているか。 */
    int sending_active;      /**< N:1 モードの送信中のピア数 (active_sender_count) に数えているか (1: 送信中)。 */
    int resume_pending;      /**< 通信記録による要求を取り消した処理の中で、解除をまだ送出していないか (1: 未送出)。 */
    uint32_t peer_window_size; /**< 相手が知らせた window_size。0 は不明。 */
    uint32_t
        received_next; /**< 相手へ知らせる「次に受け取る番号」。受信の状態を作り直しても、前に知らせた番号より戻さない。 */
    uint32_t received_first; /**< 相手へ知らせる「受け取り始めの番号」。 */
    int is_skipped;          /**< このセッションで途中のデータを利用者へ渡せなかったことがあるか (1: ある)。 */
    int first_update_pending; /**< multicast と broadcast の受信者で、採用した後の最初の更新をまだ送出していないか (1: 未送出)。 */
    uint32_t first_update_position; /**< 採用した後の最初の更新を送出する位置 (前回知らせた時点から受信した数)。 */
    uint32_t _pad_first_update;     /**< 8 [byte] アラインメント用の明示パディングです。 */
} flow_account;

/**
 *  受信側のフロー制御の資源。mutex で保護する。
 *  ロック順は peers_mutex (または tcp_recv_mutex) -> send_window_mutex (または peer->send_window_mutex)
 *  -> fc->mutex -> (tcp_send_mutex または certificate_mutex -> callback_mutex) とする。
 *  fc->mutex の内側で peers_mutex および send_window_mutex を取得してはならない。
 *  TCP の経路の全体の順は、potr_context.h の tcp_recv_mutex の説明を参照。
 */
struct potr_internal_flow_control
{
    cplat_local_lock *mutex;         /**< 占有量と状態の遷移、およびフロー制御パケットの送出を一組として保護する。 */
    flow_account *accounts;          /**< N:1 モードの相手の一覧 (登録順)。 */
    flow_account service;            /**< N:1 モード以外の相手。 */
    uint64_t capacity;               /**< 容量 [byte]。 */
    uint64_t suppress_size;          /**< 抑制を要求するしきい値 [byte]。 */
    uint64_t resume_size;            /**< 解除するしきい値 [byte]。 */
    uint64_t receive_buffer_size;    /**< OS の受信バッファーの大きさ [byte]。 */
    uint64_t receive_buffer_payload; /**< 受信バッファーの幅を求めた、1 パケットのペイロードの最大長 [byte]。 */
    uint64_t
        receive_buffer_width;     /**< 受信バッファーの幅 [パケット] (N:1 モードのピア数による分割と下限の適用の前)。 */
    uint64_t grant_seq_counter;   /**< 許可を与えた順序を記録する単調増加カウンター。 */
    uint64_t grant_try_epoch;     /**< 順番の許可の走査ごとに増やす世代番号。 */
    int turn_grant_retry;         /**< 順番の許可の送出失敗で、空き枠の再割り当てが必要か。 */
    int receive_buffer_used;      /**< OS の受信バッファーに基づく送出上限を使うか (1: 使う)。 */
    int one_to_many_receiver;     /**< multicast と broadcast の受信者か (1: 受信者)。 */
    uint32_t window_size;         /**< 許可数を抑える自局の window_size。window_size による制限を使わない場合は 0。 */
    uint32_t active_sender_count; /**< N:1 モードで、直近の要求再送間隔の間に DATA または問い合わせを受けたピアの数。 */
    int trace_requesting;         /**< 通信記録を理由に、すべての相手へ抑制を要求中か (1: 要求中)。 */
    int trace_only; /**< 通信記録による要求と解除のためだけに作った資源か (1: 記録を有効にした時点で作った資源)。 */
    uint32_t _pad;  /**< パディング (構造体サイズを 8 [byte] の倍数に揃える)。 */
    cplat_ipv4_endpoint reply[POTR_MAX_PATH]; /**< UDP の返送先 (N:1 モード以外)。受信スレッドが更新する。 */
};

static int get_receive_buffer_size(cplat_socket receive_socket, uint64_t *size);
static int query_receive_buffer_size(const potr_context *ctx, uint64_t *size);
static int is_unlimited_receiver(const potr_context *ctx);
static int is_unlimited_mode(const struct potr_internal_flow_control *fc);
static struct potr_internal_flow_control *create_resource(void);
static void free_resource(struct potr_internal_flow_control *fc);
static void *create_trace_resource(void);
static void destroy_trace_resource(void *resource);
static uint8_t request_reasons(const struct potr_internal_flow_control *fc, const flow_account *account);
static int is_requesting(const struct potr_internal_flow_control *fc, const flow_account *account);
static void clear_sending_active(struct potr_internal_flow_control *fc, flow_account *account);
static flow_account *find_account(const potr_context *ctx, struct potr_internal_flow_control *fc, potr_peer_id peer_id,
                                  int create);
static void remove_account(struct potr_internal_flow_control *fc, flow_account *target);
static void refresh_reply(const potr_context *ctx, struct potr_internal_flow_control *fc);
static int send_state(potr_context *ctx, struct potr_internal_flow_control *fc, const flow_account *account,
                      potr_flow_control_state state, uint32_t send_limit, uint8_t reasons);
static uint64_t received_packet_payload(const potr_context *ctx, potr_peer_id peer_id);
static uint64_t largest_packet_payload(const potr_context *ctx);
static void update_buffer_width(potr_context *ctx, struct potr_internal_flow_control *fc);
static uint64_t total_buffer_width(const struct potr_internal_flow_control *fc);
static uint64_t multi_peer_width(const struct potr_internal_flow_control *fc);
static int is_turn_mode(const potr_context *ctx, const struct potr_internal_flow_control *fc);
static int account_has_grant(const flow_account *account);
static uint32_t account_remaining_grant(const flow_account *account);
static int account_grant_expired(const potr_context *ctx, const flow_account *account, cplat_monotonic_time now,
                                 int has_now);
static uint32_t account_effective_remaining_grant(const potr_context *ctx, const flow_account *account,
                                                  cplat_monotonic_time now, int has_now);
static uint32_t occupancy_allowance(const struct potr_internal_flow_control *fc, const flow_account *account);
static uint32_t buffer_allowance(const potr_context *ctx, const struct potr_internal_flow_control *fc,
                                 const flow_account *account);
static uint32_t send_allowance(const potr_context *ctx, const struct potr_internal_flow_control *fc,
                               const flow_account *account);
static void record_notified(const potr_context *ctx, struct potr_internal_flow_control *fc, flow_account *account,
                            uint32_t send_limit);
static potr_flow_control_state current_state(const struct potr_internal_flow_control *fc, const flow_account *account);
static int mark_sending_active(struct potr_internal_flow_control *fc, flow_account *account, cplat_monotonic_time now);
static uint32_t turn_grant_allowance(const struct potr_internal_flow_control *fc, const flow_account *account);
static int dispatch_turn_grants(potr_context *ctx, struct potr_internal_flow_control *fc, potr_peer_id target_peer_id,
                                cplat_monotonic_time now, int has_now);
static uint32_t window_allowance(const struct potr_internal_flow_control *fc, const flow_account *account);
static int below_resume(const struct potr_internal_flow_control *fc, const flow_account *account);
static int has_send_limit(const struct potr_internal_flow_control *fc, const flow_account *account);
static void notify_state(potr_context *ctx, struct potr_internal_flow_control *fc, flow_account *account,
                         potr_flow_control_state state);
static void notify_without_limit(potr_context *ctx, struct potr_internal_flow_control *fc, const flow_account *account,
                                 potr_flow_control_state state, uint8_t reasons);
static void notify_current(potr_context *ctx, struct potr_internal_flow_control *fc, flow_account *account);
static void notify_unlimited(potr_context *ctx, struct potr_internal_flow_control *fc, flow_account *account);
static void adopt_session(struct potr_internal_flow_control *fc, flow_account *account, uint32_t session_id,
                          const cplat_utc_time *session_ts);
static potr_internal_optional_monotonic_time next_request_time(const potr_context *ctx,
                                                               potr_internal_optional_monotonic_time now);
static void start_request(potr_context *ctx, struct potr_internal_flow_control *fc, flow_account *account,
                          potr_internal_optional_monotonic_time now);
static void send_request(potr_context *ctx, struct potr_internal_flow_control *fc, flow_account *account,
                         potr_internal_optional_monotonic_time now);
static void sync_trace_request_locked(potr_context *ctx, struct potr_internal_flow_control *fc,
                                      cplat_monotonic_time now);
static void request_trace_suppression(potr_context *ctx, struct potr_internal_flow_control *fc,
                                      cplat_monotonic_time now);
static void release_trace_suppression(potr_context *ctx, struct potr_internal_flow_control *fc,
                                      cplat_monotonic_time now);
static void resume_after_trace(potr_context *ctx, struct potr_internal_flow_control *fc, flow_account *account);
static void judge_progress(potr_context *ctx, struct potr_internal_flow_control *fc, flow_account *account);
static int shrinks_idle_limit(potr_type type);
static void tick_account(potr_context *ctx, struct potr_internal_flow_control *fc, flow_account *account,
                         cplat_monotonic_time now);
static void on_query(potr_context *ctx, struct potr_internal_peer_context *peer, const potr_packet *pkt);
static void accept_receive_notice(potr_context *ctx, const potr_packet *pkt, uint8_t reasons, cplat_monotonic_time now);
static cplat_timespan recheck_wait(cplat_monotonic_time now, potr_internal_optional_monotonic_time until);
static int is_request_without_limit(const potr_packet *pkt);
static uint32_t read_next_seq(const potr_internal_window *window, cplat_local_lock *window_mutex);
static potr_internal_optional_monotonic_time earlier_monotonic_time(potr_internal_optional_monotonic_time current,
                                                                    potr_internal_optional_monotonic_time candidate);
static cplat_monotonic_time later_monotonic_time(cplat_monotonic_time first, cplat_monotonic_time second);
static void send_query_packet(potr_context *ctx, potr_internal_tx_session *session, const potr_packet *packet,
                              const cplat_ipv4_endpoint *dest);
static void send_receiver_progress_query(potr_context *ctx, cplat_monotonic_time now, uint32_t next_seq);
static int query_timer_due_typed(potr_internal_optional_monotonic_time *next_at, cplat_timespan *interval,
                                 cplat_timespan max_interval, cplat_monotonic_time now);
static potr_internal_optional_monotonic_time advance_query_timer(potr_context *ctx,
                                                                 struct potr_internal_peer_context *peer,
                                                                 cplat_monotonic_time now, uint32_t next_seq);
static int finish_limit_expiry(potr_context *ctx, uint64_t send_limit, cplat_monotonic_time received_at,
                               cplat_monotonic_time last_packet_at);
static int expire_limit_if_unchanged(potr_context *ctx, uint64_t send_limit, cplat_monotonic_time received_at,
                                     cplat_monotonic_time last_packet_at);
static int refresh_request(potr_context *ctx, cplat_monotonic_time now,
                           potr_internal_optional_monotonic_time *expire_at_out);
static int peer_state_locked(potr_context *ctx, potr_internal_peer_context *peer, cplat_monotonic_time now,
                             int allow_query, uint32_t *allowance_out);
static potr_internal_flow_stall_kind peer_stall_locked(potr_context *ctx, potr_internal_peer_context *peer,
                                                       cplat_monotonic_time now);
static cplat_timespan slow_peer_reject_duration(const potr_context *ctx);
static int slow_peer_reject_expired(const potr_internal_slow_peer_reject_entry *entry, cplat_monotonic_time now,
                                    cplat_timespan duration);
static void slow_peer_reject_clear(potr_context *ctx, potr_internal_slow_peer_reject_entry *entry);
static uint32_t max_occupancy_allowance(const struct potr_internal_flow_control *fc, const flow_account *account);
static uint32_t report_max_allowance(const struct potr_internal_flow_control *fc, const flow_account *account);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_flow_control_resolve(const potr_service_def *service, const potr_global_config *global,
                                       potr_role role, const potr_time_setting *effective_health_interval,
                                       potr_internal_flow_control_config *config)
{
    uint32_t disabled_err = 0U;
    int ret = potr_internal_flow_control_resolve_values(service, global, role, effective_health_interval, config,
                                                        &disabled_err);
    if (ret != POTR_OK)
    {
        return ret;
    }

    if (is_raw_type(service->type))
    {
        return POTR_OK;
    }

    if (disabled_err != 0U)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "flow_control: service_id=%" PRId64 " POTR_FLOW_CONTROL_DISABLED is not allowed for this field",
                   service->service_id);
        return POTR_ERR_INVALID_CONFIG;
    }

    if (config->suppress_percent < 1U || config->suppress_percent > POTR_PERCENT_MAX || config->resume_percent < 1U ||
        config->resume_percent >= config->suppress_percent)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "flow_control: service_id=%" PRId64 " invalid thresholds suppress_percent=%u resume_percent=%u"
                   " (1 <= resume < suppress <= 100)",
                   service->service_id, (unsigned)config->suppress_percent, (unsigned)config->resume_percent);
        return POTR_ERR_INVALID_CONFIG;
    }

    {
        int order = 0;
        if (cplat_timespan_is_zero(config->request_interval) ||
            cplat_timespan_compare(&config->request_lifetime, &config->request_interval, &order) != CPLAT_OK ||
            order <= 0)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                       "flow_control: service_id=%" PRId64 " invalid request interval/lifetime"
                       " (0 < interval < lifetime)",
                       service->service_id);
            return POTR_ERR_INVALID_CONFIG;
        }
    }

    if (cplat_timespan_is_zero(config->grace))
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "flow_control: service_id=%" PRId64 " grace duration must be positive",
                   service->service_id);
        return POTR_ERR_INVALID_CONFIG;
    }

    if (config->excluded_receiver_percent > POTR_PERCENT_MAX)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "flow_control: service_id=%" PRId64 " invalid excluded_receiver_percent=%u (max: 100)",
                   service->service_id, (unsigned)config->excluded_receiver_percent);
        return POTR_ERR_INVALID_CONFIG;
    }

    if (config->receive_buffer_percent > POTR_PERCENT_MAX)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "flow_control: service_id=%" PRId64 " invalid receive_buffer_percent=%u (1 <= percent <= 100)",
                   service->service_id, (unsigned)config->receive_buffer_percent);
        return POTR_ERR_INVALID_CONFIG;
    }

    if (config->capacity == 0U)
    {
        return POTR_OK;
    }

    /*
     * 送出上限で止まった後に、フラグメントの途中にあった最大長のメッセージ 1 件が完成するだけで容量を超える構成は、
     * 切断になりうるため受け付けない。要求のしきい値から容量までの余裕を、桁あふれしない 64 ビットで求める。
     */
    {
        uint64_t margin = (uint64_t)config->capacity - (uint64_t)config->capacity * config->suppress_percent / 100U;

        if (margin < (uint64_t)global->max_message_size)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                       "flow_control: service_id=%" PRId64 " margin above suppress threshold=%" PRIu64
                       " (capacity=%u suppress_percent=%u) is smaller than max_message_size=%u",
                       service->service_id, margin, (unsigned)config->capacity, (unsigned)config->suppress_percent,
                       (unsigned)global->max_message_size);
            return POTR_ERR_INVALID_CONFIG;
        }
    }

    /* 一対多の送信側は、受信報告で受信者数を把握する。受信報告を送らない受信側の構成は受け付けない。 */
    if (is_shared_destination_receiver(service->type, role) &&
        (effective_health_interval == NULL || effective_health_interval->control != POTR_TIME_CONTROL_VALUE ||
         cplat_timespan_is_zero(effective_health_interval->value)))
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "flow_control: service_id=%" PRId64
                   " multicast/broadcast receiver requires a positive health interval",
                   service->service_id);
        return POTR_ERR_INVALID_CONFIG;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_flow_control_start(potr_context *ctx)
{
    struct potr_internal_flow_control *fc;
    uint64_t buffer_size = 0U;
    int buffer_used = 0;

    if (ctx == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (ctx->flow_control_config.capacity == 0U && ctx->flow_control_config.receive_buffer_percent == 0U &&
        ctx->flow_control_config.window_limited == 0U && !is_unlimited_receiver(ctx))
    {
        return POTR_OK;
    }

    /* 送出上限の許可数を max_payload で求めるため、送出上限を使う構成では 0 を受け付けない (サービスを開く処理が 64 以上を検査済み)。 */
    if ((ctx->flow_control_config.capacity != 0U || ctx->flow_control_config.receive_buffer_percent != 0U) &&
        ctx->global.max_payload == 0U)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    /* 大きさを取得できなかった場合は、警告を記録し、このハンドルでは OS の受信バッファーに基づく送出上限を使わない。 */
    if (ctx->flow_control_config.receive_buffer_percent != 0U &&
        query_receive_buffer_size(ctx, &buffer_size) == POTR_OK)
    {
        buffer_used = 1;
    }

    /* 送出上限を使わず、上限なしの通知も行わない場合は資源を生成しない。 */
    if (ctx->flow_control_config.capacity == 0U && buffer_used == 0 && ctx->flow_control_config.window_limited == 0U &&
        !is_unlimited_receiver(ctx))
    {
        return POTR_OK;
    }

    fc = (struct potr_internal_flow_control *)cplat_calloc(1U, sizeof(*fc));
    if (fc == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    if (cplat_local_lock_create(&fc->mutex) != CPLAT_OK)
    {
        cplat_free(fc);
        return POTR_ERR_UNKNOWN;
    }

    fc->capacity = ctx->flow_control_config.capacity;
    fc->suppress_size = fc->capacity * ctx->flow_control_config.suppress_percent / 100U;
    fc->resume_size = fc->capacity * ctx->flow_control_config.resume_percent / 100U;
    fc->receive_buffer_used = buffer_used;
    fc->receive_buffer_size = buffer_size;
    fc->window_size = (ctx->flow_control_config.window_limited != 0U) ? (uint32_t)ctx->global.window_size : 0U;
    ctx->flow_receive_buffer_width = 0U;
    update_buffer_width(ctx, fc);

    fc->one_to_many_receiver = is_shared_destination_receiver(ctx->service.type, ctx->role);
    fc->service.peer_id = POTR_PEER_NA;
    fc->service.packet_payload = potr_internal_send_payload_limit(ctx, NULL);
    ctx->flow_control = fc;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_flow_control_stop(potr_context *ctx)
{
    struct potr_internal_flow_control *fc;

    if (ctx == NULL || ctx->flow_control == NULL)
    {
        return;
    }

    fc = ctx->flow_control;
    ctx->flow_control = NULL;
    ctx->flow_receive_buffer_width = 0U;
    free_resource(fc);
}

/* Doxygen コメントは、宣言に記載 */

const potr_internal_trace_request_resource_ops *potr_internal_flow_control_trace_resource_ops(const potr_context *ctx)
{
    static const potr_internal_trace_request_resource_ops trace_resource_ops = {create_trace_resource,
                                                                                destroy_trace_resource};

    if (ctx == NULL || ctx->flow_control != NULL || !is_shared_destination_receiver(ctx->service.type, ctx->role))
    {
        return NULL;
    }

    return &trace_resource_ops;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_flow_control_sync_trace_resource(potr_context *ctx, cplat_monotonic_time now)
{
    struct potr_internal_flow_control *fc;

    if (ctx == NULL || ctx->trace_recorder == NULL || !is_shared_destination_receiver(ctx->service.type, ctx->role))
    {
        return;
    }

    fc = ctx->flow_control;

    if (fc == NULL)
    {
        /* 資源は、受付を始める前に用意される。受付を始めていない間に受け取ると、次の判定で解放することになる。 */
        if (potr_internal_trace_recorder_is_recording(ctx->trace_recorder) == 0)
        {
            return;
        }

        fc = (struct potr_internal_flow_control *)potr_internal_trace_recorder_take_request_resource(
            ctx->trace_recorder);
        if (fc == NULL)
        {
            return;
        }

        fc->trace_only = 1;
        fc->one_to_many_receiver = 1;
        fc->service.peer_id = POTR_PEER_NA;
        fc->service.packet_payload = potr_internal_send_payload_limit(ctx, NULL);
        ctx->flow_control = fc;
        return;
    }

    if (fc->trace_only == 0 || potr_internal_trace_recorder_is_recording(ctx->trace_recorder) != 0)
    {
        return;
    }

    /* 記録が止まった。要求中であれば解除を送出してから、資源を解放する。この資源を参照するのは受信スレッドだけである。 */
    cplat_local_lock_lock(fc->mutex, cplat_timespan_infinity());
    refresh_reply(ctx, fc);

    if (fc->trace_requesting != 0)
    {
        release_trace_suppression(ctx, fc, now);
    }

    cplat_local_lock_unlock(fc->mutex);
    potr_internal_flow_control_stop(ctx);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_flow_control_sync_trace(potr_context *ctx)
{
    struct potr_internal_flow_control *fc;
    cplat_monotonic_time now = {0, 0};

    if (ctx == NULL || ctx->trace_recorder == NULL || ctx->flow_control == NULL || ctx->is_multi_peer)
    {
        return;
    }

    /* 時刻を取得できない場合は、次の周期処理で反映する。 */
    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        return;
    }

    fc = ctx->flow_control;
    cplat_local_lock_lock(fc->mutex, cplat_timespan_infinity());
    refresh_reply(ctx, fc);
    sync_trace_request_locked(ctx, fc, now);
    cplat_local_lock_unlock(fc->mutex);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_flow_control_admit(potr_context *ctx, potr_peer_id peer_id, uint32_t session_id,
                                     const cplat_utc_time *session_ts, size_t size)
{
    struct potr_internal_flow_control *fc;
    flow_account *account;
    cplat_monotonic_time now_value;
    potr_internal_optional_monotonic_time now = potr_internal_optional_monotonic_time_none();
    int result = POTR_OK;

    if (ctx == NULL || ctx->flow_control == NULL || session_ts == NULL)
    {
        return POTR_OK;
    }

    fc = ctx->flow_control;

    /* 容量が 0 の受信側 (OS の受信バッファーに基づく送出上限だけを使う受信側) は、占有量を数えない。容量は開始後は不変である。 */
    if (fc->capacity == 0U)
    {
        return POTR_OK;
    }

    /* 要求の再送時刻の取得に失敗した場合は未設定にし、次の周期処理で再送します。 */
    if (cplat_monotonic_time_now(&now_value) == CPLAT_OK)
    {
        potr_internal_optional_monotonic_time_set(&now, now_value);
    }

    cplat_local_lock_lock(fc->mutex, cplat_timespan_infinity());
    refresh_reply(ctx, fc);
    account = find_account(ctx, fc, peer_id, 1);

    if (account == NULL)
    {
        /* 記録を確保できない場合は、計数せずに受け入れる。受信を止めるより、通知を続けることを優先する。 */
        cplat_local_lock_unlock(fc->mutex);
        return POTR_OK;
    }

    adopt_session(fc, account, session_id, session_ts);

    if (account->refused != 0 || (uint64_t)size > fc->capacity - account->occupancy)
    {
        /*
         * 容量を超える DATA は受け入れない。呼び出し元がこの相手を切断する。
         * 片方向 UDP の送信者は受信者の切断を知らずに送出を続けるため、抑制の要求を続ける。
         * そのほかの通信種別は、切断によって相手の送出が止まるため、要求をやめる。
         */
        if (account->refused == 0)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                       "flow_control[service_id=%" PRId64 "]: peer=%" PRIu64 " capacity exceeded"
                       " (occupancy=%" PRIu64 " len=%zu capacity=%" PRIu64 "), disconnecting",
                       ctx->service.service_id, peer_id, account->occupancy, size, fc->capacity);
        }

        account->refused = 1;
        clear_sending_active(fc, account);

        if (is_oneway_udp_type(ctx->service.type))
        {
            if (account->capacity_requesting == 0)
            {
                start_request(ctx, fc, account, now);
            }
        }
        else
        {
            account->capacity_requesting = 0;
        }

        result = POTR_ERR_FULL;
    }
    else
    {
        account->occupancy += (uint64_t)size;

        if (account->capacity_requesting == 0 && account->occupancy > fc->suppress_size)
        {
            start_request(ctx, fc, account, now);
            POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                       "flow_control[service_id=%" PRId64 "]: peer=%" PRIu64
                       " requested suppression (occupancy=%" PRIu64 ")",
                       ctx->service.service_id, peer_id, account->occupancy);
        }
    }

    cplat_local_lock_unlock(fc->mutex);

    return result;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_flow_control_on_received(potr_context *ctx, potr_peer_id peer_id, uint32_t session_id,
                                            const cplat_utc_time *session_ts, uint32_t next_seq, int data_packet,
                                            size_t expanded_size)
{
    struct potr_internal_flow_control *fc;
    flow_account *account;
    int idle_gap = 0;
    uint32_t prev_remaining;
    int became_active = 0;
    int has_now = 0;
    cplat_monotonic_time now = {0, 0};

    if (ctx == NULL || ctx->flow_control == NULL || session_ts == NULL)
    {
        return;
    }

    fc = ctx->flow_control;
    cplat_local_lock_lock(fc->mutex, cplat_timespan_infinity());
    refresh_reply(ctx, fc);
    account = find_account(ctx, fc, peer_id, 1);

    /* 記録を確保できない相手と、容量超過で受信を再開しない相手には、送出上限を知らせない。 */
    if (account == NULL || account->refused != 0)
    {
        cplat_local_lock_unlock(fc->mutex);
        return;
    }

    adopt_session(fc, account, session_id, session_ts);
    prev_remaining = account_remaining_grant(account);

    /*
     * 圧縮した DATA パケットの展開後の大きさの最大値を、既存の fc->mutex の下でセッションごとに記録する。
     * 占有量による許可数の計算で、相手が送るペイロードの最大長との大きいほうを使い、展開後の容量超過を防ぐ。
     */
    if (data_packet != 0 && (uint64_t)expanded_size > account->max_packet_size)
    {
        account->max_packet_size = (uint64_t)expanded_size;
    }

    /*
     * 送出上限を使わない受信側は、最初に送出できる時点で「上限なし」を 1 回だけ送出する。
     */
    if (is_unlimited_mode(fc))
    {
        account->next_seq = next_seq;
        account->has_next_seq = 1;

        if (account->notified == 0)
        {
            notify_unlimited(ctx, fc, account);
        }

        cplat_local_lock_unlock(fc->mutex);
        return;
    }

    /*
     * 次に受信する通番をまだ受け取っていなかった場合 (抑制の要求だけを先に送出した場合を含む) と、
     * 前回知らせた時点より前へ戻った場合 (受信ウィンドウの初期化) は、送出上限を知らせ直す。
     */
    if (account->has_next_seq == 0 || (account->notified != 0 && (int32_t)(next_seq - account->notified_base) < 0))
    {
        account->notified = 0;
        prev_remaining = 0U;
    }

    /*
     * 片方向と双方向の UDP (multicast と broadcast を除く) では、最後の DATA の受理から有効期限の半分以上途切れた後の DATA の受理で、
     * 送出上限の更新を送出する (送信側が未使用の許可を初期の幅へ縮めた後の回復を早めるため)。
     * N:1 モードで OS の受信バッファーに基づく送出上限を使う場合は、同じ現在時刻で送信中のピアも記録する。
     */
    if (data_packet != 0 && shrinks_idle_limit(ctx->service.type))
    {
        if (cplat_monotonic_time_now(&now) == CPLAT_OK)
        {
            cplat_timespan half_lifetime = ctx->flow_control_config.request_lifetime;
            cplat_timespan half_lifetime_span = {0, 0};
            cplat_monotonic_time half_deadline = {0, 0};
            int64_t lifetime_ns = 0;
            int order = 0;

            if (cplat_timespan_to_nanoseconds(&half_lifetime, &lifetime_ns) == CPLAT_OK)
            {
                (void)cplat_timespan_from_nanoseconds(lifetime_ns / 2, &half_lifetime_span);
            }

            has_now = 1;

            if (potr_internal_optional_monotonic_time_is_set(&account->last_data_at) &&
                !cplat_timespan_is_zero(half_lifetime_span) &&
                cplat_monotonic_time_add_timespan(&account->last_data_at.value, &half_lifetime_span, &half_deadline) ==
                    CPLAT_OK &&
                cplat_monotonic_time_compare(&now, &half_deadline, &order) == CPLAT_OK && order >= 0)
            {
                idle_gap = 1;
            }

            potr_internal_optional_monotonic_time_set(&account->last_data_at, now);

            if (ctx->is_multi_peer && fc->receive_buffer_used != 0)
            {
                became_active = mark_sending_active(fc, account, now);
            }
        }
    }

    account->next_seq = next_seq;

    if (account->has_next_seq == 0 || (int32_t)(next_seq - account->received_next) > 0)
    {
        account->received_next = next_seq;
    }

    account->has_next_seq = 1;

    if (is_turn_mode(ctx, fc))
    {
        int granted_self = 0;

        if (became_active != 0 || fc->turn_grant_retry != 0)
        {
            if (has_now == 0 && cplat_monotonic_time_now(&now) == CPLAT_OK)
            {
                has_now = 1;
            }

            granted_self = dispatch_turn_grants(ctx, fc, account->peer_id, now, has_now);
        }

        if (account->notified == 0)
        {
            notify_current(ctx, fc, account);
        }
        else if (data_packet != 0 && !is_requesting(fc, account))
        {
            uint32_t remaining = account_remaining_grant(account);
            int exhausted = prev_remaining > 0U && remaining == 0U;
            int crossed_refill = prev_remaining > (uint32_t)POTR_FLOW_TURN_REFILL_TRIGGER_REMAINING &&
                                 remaining <= (uint32_t)POTR_FLOW_TURN_REFILL_TRIGGER_REMAINING;

            if (exhausted != 0 || crossed_refill != 0)
            {
                /* 許可を使い終えた時点で占有量が高ければ抑制を要求する。 */
                if (exhausted != 0 && !below_resume(fc, account))
                {
                    start_request(ctx, fc, account,
                                  has_now != 0 ? potr_internal_optional_monotonic_time_some(now)
                                               : potr_internal_optional_monotonic_time_none());
                    POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                               "flow_control[service_id=%" PRId64 "]: peer=%" PRIu64
                               " requested suppression at send limit"
                               " (occupancy=%" PRIu64 ")",
                               ctx->service.service_id, account->peer_id, account->occupancy);
                }

                (void)dispatch_turn_grants(ctx, fc, POTR_PEER_NA, now, has_now);
            }
            else if (idle_gap != 0 && granted_self == 0)
            {
                notify_state(ctx, fc, account, POTR_FLOW_CONTROL_STATE_RESUME);
            }
        }
    }
    else if (account->notified == 0)
    {
        /* 相手にまだ送出上限を知らせていないため、最初に送出できる時点で知らせる。 */
        notify_current(ctx, fc, account);
    }
    else if (data_packet != 0 && !is_requesting(fc, account))
    {
        if (idle_gap != 0)
        {
            notify_state(ctx, fc, account, POTR_FLOW_CONTROL_STATE_RESUME);
        }
        else
        {
            judge_progress(ctx, fc, account);
        }
    }

    cplat_local_lock_unlock(fc->mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_flow_control_on_window_size(potr_context *ctx, potr_peer_id peer_id, uint32_t session_id,
                                               const cplat_utc_time *session_ts, uint32_t window_size)
{
    struct potr_internal_flow_control *fc;
    flow_account *account;

    if (ctx == NULL || session_ts == NULL || ctx->flow_control_config.window_limited == 0U || ctx->flow_control == NULL)
    {
        return;
    }

    fc = ctx->flow_control;
    cplat_local_lock_lock(fc->mutex, cplat_timespan_infinity());
    account = find_account(ctx, fc, peer_id, 1);

    if (account != NULL && account->refused == 0)
    {
        adopt_session(fc, account, session_id, session_ts);

        if (account->peer_window_size == 0U)
        {
            account->peer_window_size = window_size;

            /*
             * 相手の window_size が分かるまでは 1 個だけを許可しているため、広い範囲を次の契機で知らせ直す。
             * 順番の許可では、知らせた許可の合計で全体の幅を守るため、許可の補充に任せる。
             */
            if (!is_turn_mode(ctx, fc))
            {
                account->notified = 0;
            }
        }
    }

    cplat_local_lock_unlock(fc->mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_flow_control_on_receive_start(potr_context *ctx, potr_peer_id peer_id,
                                                 const potr_internal_receive_start *start, uint32_t next_seq)
{
    struct potr_internal_flow_control *fc;
    flow_account *account;

    if (ctx == NULL || start == NULL || ctx->flow_control_config.window_limited == 0U || ctx->flow_control == NULL)
    {
        return;
    }

    fc = ctx->flow_control;
    cplat_local_lock_lock(fc->mutex, cplat_timespan_infinity());
    account = find_account(ctx, fc, peer_id, 1);

    if (account != NULL && account->refused == 0)
    {
        adopt_session(fc, account, start->session_id, &start->session_ts);

        if (account->has_next_seq == 0 || account->received_first != start->received_first ||
            account->is_skipped != start->is_skipped)
        {
            account->notified = 0;
        }

        account->next_seq = next_seq;
        account->has_next_seq = 1;
        account->received_next = start->received_next;
        account->received_first = start->received_first;
        account->is_skipped = start->is_skipped;
    }

    cplat_local_lock_unlock(fc->mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_flow_control_release(potr_context *ctx, potr_peer_id peer_id, size_t size)
{
    struct potr_internal_flow_control *fc;
    flow_account *account;

    /*
     * 容量が 0 の受信側は占有量を数えないため、減算と解除の判定を行わない。
     * 通信記録による要求のためだけに作る資源は、受信スレッドが記録の開始と停止に合わせて付け外しする。
     * 通知スレッドがその資源を参照しないよう、開始後は不変の設定値で先に判定する。
     */
    if (ctx == NULL || ctx->flow_control_config.capacity == 0U || ctx->flow_control == NULL)
    {
        return;
    }

    fc = ctx->flow_control;

    /* N:1 モードでは、ピアの宛先を参照して送出するため、peers_mutex、fc->mutex の順に取得する。 */
    if (ctx->is_multi_peer)
    {
        cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
    }

    cplat_local_lock_lock(fc->mutex, cplat_timespan_infinity());
    account = find_account(ctx, fc, peer_id, 0);

    if (account != NULL)
    {
        if ((uint64_t)size > account->occupancy)
        {
            account->occupancy = 0U;
        }
        else
        {
            account->occupancy -= (uint64_t)size;
        }

        if (account->occupancy < fc->resume_size)
        {
            if (account->capacity_requesting != 0)
            {
                account->capacity_requesting = 0;

                /*
                 * 解除は、下回ったことを検出した時点で、新しい送出上限を載せて即時に 1 回送出する。
                 * 通信記録による要求が残っている場合は、解除ではなく、残る理由だけの要求を送出する。
                 */
                if (is_requesting(fc, account))
                {
                    cplat_monotonic_time now_value;
                    potr_internal_optional_monotonic_time now = potr_internal_optional_monotonic_time_none();

                    /* 時刻は要求の再送の予定にだけ使い、失敗時は未設定にして次の周期処理で再送する。 */
                    if (cplat_monotonic_time_now(&now_value) == CPLAT_OK)
                    {
                        potr_internal_optional_monotonic_time_set(&now, now_value);
                    }

                    send_request(ctx, fc, account, now);
                }
                else if (is_turn_mode(ctx, fc))
                {
                    cplat_monotonic_time now = {0, 0};
                    int has_now = cplat_monotonic_time_now(&now) == CPLAT_OK;
                    int granted_self = dispatch_turn_grants(ctx, fc, account->peer_id, now, has_now);

                    if (granted_self == 0)
                    {
                        notify_state(ctx, fc, account, POTR_FLOW_CONTROL_STATE_RESUME);
                    }
                }
                else
                {
                    notify_state(ctx, fc, account, POTR_FLOW_CONTROL_STATE_RESUME);
                }

                POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                           "flow_control[service_id=%" PRId64 "]: peer=%" PRIu64 " resumed (occupancy=%" PRIu64
                           " remaining_reasons=0x%02x)",
                           ctx->service.service_id, peer_id, account->occupancy,
                           (unsigned)request_reasons(fc, account));
            }

            if (account->refused != 0)
            {
                account->refused = 0;

                /* 受信を再開しない間は、通信記録による要求を送っていない。次の周期処理で、待たずに要求する。 */
                if (fc->trace_requesting != 0)
                {
                    potr_internal_optional_monotonic_time_clear(&account->next_request_at);
                }

                POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                           "flow_control[service_id=%" PRId64 "]: peer=%" PRIu64 " accepts reception again",
                           ctx->service.service_id, peer_id);
            }
        }

        /*
         * N:1 モードでは、占有量が 0 になり、ピアが解放済みの相手の記録を解放する。
         * 接続中のピアの記録は、知らせた送出上限を保つため残す (解放すると次の DATA で知らせ直すことになる)。
         */
        if (ctx->is_multi_peer && account->occupancy == 0U && account->refused == 0 &&
            potr_internal_peer_find_by_id(ctx, peer_id) == NULL)
        {
            remove_account(fc, account);
        }
    }

    cplat_local_lock_unlock(fc->mutex);

    if (ctx->is_multi_peer)
    {
        cplat_local_lock_unlock(ctx->peers_mutex);
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_flow_control_tick(potr_context *ctx, cplat_monotonic_time now)
{
    struct potr_internal_flow_control *fc;
    cplat_monotonic_time deadline;
    int order = 0;

    if (ctx == NULL || ctx->flow_control == NULL)
    {
        return;
    }

    fc = ctx->flow_control;

    if (ctx->is_multi_peer)
    {
        cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
    }

    cplat_local_lock_lock(fc->mutex, cplat_timespan_infinity());
    refresh_reply(ctx, fc);
    sync_trace_request_locked(ctx, fc, now);

    if (ctx->is_multi_peer)
    {
        flow_account **link = &fc->accounts;
        int slot_freed = 0;

        while (*link != NULL)
        {
            flow_account *account = *link;

            /*
             * 占有量が 0 で、ピアが解放された相手の記録を解放する。
             * PING だけを受けたピアの記録は、通知の消費 (release) を経ないため、ここで解放する。
             */
            if (account->occupancy == 0U && account->refused == 0 &&
                potr_internal_peer_find_by_id(ctx, account->peer_id) == NULL)
            {
                if (account_has_grant(account))
                {
                    slot_freed = 1;
                }

                clear_sending_active(fc, account);
                *link = account->next;
                cplat_free(account);
                continue;
            }

            /*
             * 直近の要求再送間隔の間に DATA も問い合わせもないピアを送信中のピアから外す。
             * 送信中でなくなっても、すでに知らせた未使用の許可は有効期限までは全体の幅に数え続ける。
             */
            if (fc->receive_buffer_used != 0 && account->sending_active != 0 &&
                !cplat_timespan_is_zero(ctx->flow_control_config.request_interval) &&
                (!potr_internal_optional_monotonic_time_is_set(&account->last_active_at) ||
                 (cplat_monotonic_time_add_timespan(&account->last_active_at.value,
                                                    &ctx->flow_control_config.request_interval,
                                                    &deadline) == CPLAT_OK &&
                  cplat_monotonic_time_compare(&now, &deadline, &order) == CPLAT_OK && order >= 0)))
            {
                clear_sending_active(fc, account);
            }

            if (fc->receive_buffer_used != 0 && account_has_grant(account) &&
                account_grant_expired(ctx, account, now, 1) != 0)
            {
                slot_freed = 1;
            }

            tick_account(ctx, fc, account, now);
            link = &account->next;
        }

        if (fc->receive_buffer_used != 0)
        {
            if (is_turn_mode(ctx, fc))
            {
                if (slot_freed != 0 || fc->turn_grant_retry != 0)
                {
                    (void)dispatch_turn_grants(ctx, fc, POTR_PEER_NA, now, 1);
                }
            }
            else
            {
                flow_account *account;

                /*
                 * 順番の許可から通常の配分へ戻った後、許可数 0 のまま待っていた送信中のピアへ
                 * 通常の配分の値を知らせて再開させる。
                 */
                for (account = fc->accounts; account != NULL; account = account->next)
                {
                    if (account->sending_active != 0 && account->notified != 0 && account->has_next_seq != 0 &&
                        account->refused == 0 && !is_requesting(fc, account) && !account_has_grant(account) &&
                        below_resume(fc, account))
                    {
                        notify_state(ctx, fc, account, POTR_FLOW_CONTROL_STATE_RESUME);
                    }
                }
            }
        }
    }
    else
    {
        tick_account(ctx, fc, &fc->service, now);
    }

    cplat_local_lock_unlock(fc->mutex);

    if (ctx->is_multi_peer)
    {
        cplat_local_lock_unlock(ctx->peers_mutex);
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_flow_control_on_peer_freed(potr_context *ctx, potr_peer_id peer_id)
{
    struct potr_internal_flow_control *fc;
    flow_account *account;
    int was_grant = 0;

    if (ctx == NULL || ctx->flow_control == NULL || !ctx->is_multi_peer)
    {
        return;
    }

    fc = ctx->flow_control;
    cplat_local_lock_lock(fc->mutex, cplat_timespan_infinity());
    account = find_account(ctx, fc, peer_id, 0);

    if (account != NULL)
    {
        if (account_has_grant(account))
        {
            was_grant = 1;
        }

        clear_sending_active(fc, account);

        if (account->occupancy == 0U && account->refused == 0)
        {
            remove_account(fc, account);
        }
    }

    /* 解放したピアを除いて幅を求め直してから、空いた枠を配る。 */
    update_buffer_width(ctx, fc);

    if (was_grant != 0 && is_turn_mode(ctx, fc))
    {
        cplat_monotonic_time now = {0, 0};
        int has_now = cplat_monotonic_time_now(&now) == CPLAT_OK;

        (void)dispatch_turn_grants(ctx, fc, POTR_PEER_NA, now, has_now);
    }

    cplat_local_lock_unlock(fc->mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_flow_control_on_payload_limit(potr_context *ctx, const struct potr_internal_peer_context *peer)
{
    struct potr_internal_flow_control *fc;
    flow_account *account;
    potr_peer_id peer_id = POTR_PEER_NA;

    if (ctx == NULL || ctx->flow_control == NULL)
    {
        return;
    }

    if (peer != NULL)
    {
        peer_id = peer->peer_id;
    }

    fc = ctx->flow_control;
    cplat_local_lock_lock(fc->mutex, cplat_timespan_infinity());

    /* まだ記録がない相手の値は、記録を作る時点で反映する。 */
    account = find_account(ctx, fc, peer_id, 0);
    if (account != NULL)
    {
        account->packet_payload = received_packet_payload(ctx, peer_id);
    }

    update_buffer_width(ctx, fc);
    cplat_local_lock_unlock(fc->mutex);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_flow_control_refused(potr_context *ctx, potr_peer_id peer_id, uint32_t session_id,
                                       const cplat_utc_time *session_ts)
{
    struct potr_internal_flow_control *fc;
    flow_account *account;
    int refused = 0;

    if (ctx == NULL || ctx->flow_control == NULL || session_ts == NULL)
    {
        return 0;
    }

    fc = ctx->flow_control;

    /* 容量 0 では受け入れ拒否へ遷移しないため、記録の探索とロックを省く。容量は開始後は不変である。 */
    if (fc->capacity == 0U)
    {
        return 0;
    }

    cplat_local_lock_lock(fc->mutex, cplat_timespan_infinity());

    if (ctx->is_multi_peer)
    {
        for (account = fc->accounts; account != NULL; account = account->next)
        {
            if (account->refused == 0)
            {
                continue;
            }

            if ((peer_id != POTR_PEER_NA && account->peer_id == peer_id) ||
                (account->session_id == session_id && account->session_ts.tv_sec == session_ts->tv_sec &&
                 account->session_ts.tv_nsec == session_ts->tv_nsec))
            {
                refused = 1;
                break;
            }
        }
    }
    else
    {
        refused = fc->service.refused;
    }

    cplat_local_lock_unlock(fc->mutex);

    return refused;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_flow_control_on_packet(potr_context *ctx, struct potr_internal_peer_context *peer,
                                          const potr_packet *pkt)
{
    potr_flow_control_state state;
    uint32_t send_limit = 0U;
    uint8_t reasons = 0U;
    uint8_t request_reasons = 0U;
    cplat_monotonic_time now;
    cplat_monotonic_time request_deadline;
    potr_internal_optional_monotonic_time expire_at = potr_internal_optional_monotonic_time_none();

    if (ctx == NULL || pkt == NULL)
    {
        return;
    }

    if (flow_control_payload_decode(pkt, &state, &send_limit, &reasons) != POTR_OK)
    {
        return;
    }

    if (state == POTR_FLOW_CONTROL_STATE_QUERY)
    {
        on_query(ctx, peer, pkt);
        return;
    }

    /*
     * 時刻を取得できない場合は、要求の期限と送出上限を破棄する時刻を決められないため、このパケットを反映しない。
     * 相手は、要求を再送周期ごとに再送し、送出上限を次の契機で送出する。
     */
    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        return;
    }

    /*
     * 上限なしは、送出上限だけに作用する。上限なしは問い合わせへの応答としても届くため、有効な抑制の要求を取り消すと、
     * 要求の再送までの間、抑制が外れる。要求は、解除、期限の経過、相手のセッションの変更、切断の判定、TCP の再接続で取り消す。
     */
    if (state == POTR_FLOW_CONTROL_STATE_UNLIMITED)
    {
        cplat_local_lock_lock(ctx->flow_limit_mutex, cplat_timespan_infinity());
        (void)potr_internal_monotonic_atomic_time_store(&ctx->flow_limit_received_at, now);
        cplat_atomic_store_u64(&ctx->flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELEASE);
        cplat_local_lock_unlock(ctx->flow_limit_mutex);

        potr_internal_send_queue_wake_flow(&ctx->send_queue);
        return;
    }

    if (state == POTR_FLOW_CONTROL_STATE_SUPPRESS)
    {
        if (cplat_monotonic_time_add_timespan(&now, &ctx->flow_control_config.request_lifetime, &request_deadline) !=
            CPLAT_OK)
        {
            return;
        }

        potr_internal_optional_monotonic_time_set(&expire_at, request_deadline);
        request_reasons = reasons;
    }

    /*
     * 送出上限は、抑制の要求と解除のどちらでも上書きする。通番で表すため、重複して届いても判定は変わらない。
     * 送出上限を運ばない印が立っている場合は、要求だけを反映し、保持している送出上限を変えない。
     */
    if (peer != NULL)
    {
        potr_internal_flow_control_peer_request_set(peer, expire_at, request_reasons);

        if ((reasons & POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT) == 0U)
        {
            const uint32_t next_seq = read_next_seq(&peer->send_window, peer->send_window_mutex);
            const potr_internal_receive_notice notice = potr_internal_receive_notice_from_packet(pkt, reasons);
            const uint32_t confirmed_seq = peer->delivery.confirmed_seq;
            potr_internal_undelivered_reason undelivered_reason = POTR_UNDELIVERED_REASON_PEER_GONE;
            uint64_t old_state = peer->flow_send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK;

            if (old_state == POTR_FLOW_SEND_LIMIT_UNNOTIFIED || old_state == POTR_FLOW_SEND_LIMIT_NO_PEER)
            {
                potr_internal_optional_monotonic_time_set(&peer->flow_first_limit_at, now);
            }

            peer->flow_limit_received_at = now;
            peer->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | (uint64_t)send_limit;

            if (potr_internal_delivery_accept_single(&peer->delivery, &notice, next_seq, now, &undelivered_reason) != 0)
            {
                potr_internal_report_undelivered(ctx, peer->peer_id, undelivered_reason, confirmed_seq, next_seq);
            }
        }

        potr_internal_flow_control_peer_sync(ctx, peer);
    }
    else
    {
        if (is_reliable_udp_type(ctx->service.type) && (reasons & POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT) == 0U)
        {
            accept_receive_notice(ctx, pkt, reasons, now);
        }

        cplat_local_lock_lock(ctx->flow_limit_mutex, cplat_timespan_infinity());
        potr_internal_flow_control_request_set_locked(ctx, expire_at, request_reasons);

        if ((reasons & POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT) == 0U)
        {
            uint64_t old_state = cplat_atomic_load_u64(&ctx->flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE) &
                                 POTR_FLOW_SEND_LIMIT_STATE_MASK;

            if (old_state == POTR_FLOW_SEND_LIMIT_UNNOTIFIED || old_state == POTR_FLOW_SEND_LIMIT_NO_PEER)
            {
                (void)potr_internal_atomic_optional_monotonic_time_store(
                    &ctx->flow_first_limit_at, potr_internal_optional_monotonic_time_some(now));
            }

            /* 受けた時刻を先に書く。送出上限を読んだ送信スレッドが、対応する時刻を必ず読めるようにするためである。 */
            (void)potr_internal_monotonic_atomic_time_store(&ctx->flow_limit_received_at, now);
            cplat_atomic_store_u64(&ctx->flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD | (uint64_t)send_limit,
                                   CPLAT_MEMORY_ORDER_RELEASE);
        }

        cplat_local_lock_unlock(ctx->flow_limit_mutex);
    }

    potr_internal_send_queue_wake_flow(&ctx->send_queue);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_flow_control_send_query(potr_context *ctx, struct potr_internal_peer_context *peer)
{
    potr_packet packet;
    potr_internal_packet_session_hdr shdr = {0};
    uint8_t payload[POTR_FLOW_CONTROL_QUERY_PAYLOAD_MAX];
    potr_internal_tx_session *session;
    const cplat_ipv4_endpoint *dest;
    uint32_t next_seq;

    if (ctx == NULL || !is_reliable_udp_type(ctx->service.type) || type_uses_shared_destination(ctx->service.type))
    {
        return;
    }

    shdr.service_id = ctx->service.service_id;

    if (peer != NULL)
    {
        shdr.session_id = peer->session_id;
        session_ts_to_hdr(&peer->session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);
        session = &peer->tx_session;
        dest = peer->dest_addr;
        next_seq = read_next_seq(&peer->send_window, peer->send_window_mutex);
    }
    else
    {
        shdr.session_id = ctx->session_id;
        session_ts_to_hdr(&ctx->session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);
        session = &ctx->tx_session;
        dest = ctx->dest_addr;
        next_seq = read_next_seq(&ctx->send_window, ctx->send_window_mutex);
    }

    if (potr_internal_packet_build_flow_control_query(&packet, &shdr, payload, next_seq,
                                                      (uint32_t)ctx->global.window_size, NULL, 0U) != POTR_OK)
    {
        return;
    }

    send_query_packet(ctx, session, &packet, dest);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_flow_control_send_receiver_query(potr_context *ctx,
                                                    const potr_internal_packet_session_hdr *receivers, size_t count)
{
    potr_packet packet;
    potr_internal_packet_session_hdr shdr = {0};
    uint8_t payload[POTR_FLOW_CONTROL_QUERY_PAYLOAD_MAX];
    size_t capacity;
    size_t sent_count = 0U;
    uint32_t next_seq;

    if (ctx == NULL || count == 0U || !is_shared_destination_sender(ctx->service.type, ctx->role))
    {
        return;
    }

    shdr.service_id = ctx->service.service_id;
    shdr.session_id = ctx->session_id;
    session_ts_to_hdr(&ctx->session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);
    next_seq = read_next_seq(&ctx->send_window, ctx->send_window_mutex);
    capacity = potr_internal_flow_control_query_capacity(ctx);

    while (sent_count < count)
    {
        size_t packet_count = count - sent_count;

        if (packet_count > capacity)
        {
            packet_count = capacity;
        }

        if (potr_internal_packet_build_flow_control_query(&packet, &shdr, payload, next_seq,
                                                          (uint32_t)ctx->global.window_size, &receivers[sent_count],
                                                          packet_count) != POTR_OK)
        {
            return;
        }

        send_query_packet(ctx, &ctx->tx_session, &packet, ctx->dest_addr);
        sent_count += packet_count;
    }
}

/* Doxygen コメントは、宣言に記載 */

size_t potr_internal_flow_control_query_capacity(const potr_context *ctx)
{
    const size_t plain_limit = potr_internal_plaintext_limit(ctx, potr_internal_send_payload_limit(ctx, NULL));
    size_t capacity = 1U;

    if (plain_limit > POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS + POTR_IDENTITY_SIZE)
    {
        capacity = (plain_limit - POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS) / POTR_IDENTITY_SIZE;
    }

    if (capacity > (size_t)POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX)
    {
        capacity = (size_t)POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX;
    }

    return capacity;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_flow_control_query_is_addressed(const potr_context *ctx, const potr_packet *pkt)
{
    size_t count;
    size_t i;

    if (!type_uses_shared_destination(ctx->service.type))
    {
        return 1;
    }

    count = flow_control_query_receiver_count(pkt);

    for (i = 0U; i < count; i++)
    {
        const uint8_t *identity = pkt->payload + POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS + i * (size_t)POTR_IDENTITY_SIZE;

        if (session_identity_matches(identity, ctx->session_id, &ctx->session_ts) != 0)
        {
            return 1;
        }
    }

    return 0;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_flow_control_on_peer_packet(potr_context *ctx, struct potr_internal_peer_context *peer,
                                               const potr_packet *pkt)
{
    cplat_monotonic_time now;
    int is_limit_notification = 0;
    int is_piggyback_limit = 0;

    if (ctx == NULL || pkt == NULL)
    {
        return;
    }

    if (!is_bidirectional_udp_type(ctx->service.type))
    {
        return;
    }

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        return;
    }

    /*
     * 問い合わせ以外のフロー制御パケットは、直後の on_packet() が送出上限を更新するため問い合わせを重ねない。
     * 送出上限を運ばないものは、送出上限を更新しないため、ほかの種別のパケットと同じく扱う。
     */
    if ((pkt->flags & POTR_FLAG_FLOW_CONTROL) != 0U && pkt->payload != NULL && pkt->payload_size >= 1U &&
        pkt->payload[0] != POTR_FLOW_CONTROL_STATE_QUERY && !is_request_without_limit(pkt))
    {
        is_limit_notification = 1;
    }
    else if ((pkt->flags & POTR_FLAG_DATA) != 0U && (pkt->flags & POTR_FLAG_SEND_LIMIT) != 0U &&
             (pkt->flags &
              (POTR_FLAG_FIN | POTR_FLAG_NACK | POTR_FLAG_REJECT | POTR_FLAG_FLOW_CONTROL | POTR_FLAG_PING)) == 0U)
    {
        /* 送出上限を相乗りした DATA パケット。この関数内で送出上限を更新するため、問い合わせを重ねない。 */
        is_piggyback_limit = 1;
        is_limit_notification = 1;
    }

    if (peer != NULL)
    {
        peer->flow_last_packet_at = now;

        if (is_piggyback_limit != 0)
        {
            uint64_t state = peer->flow_send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK;
            uint32_t send_limit = pkt->ack_num;

            /*
             * 保持している送出上限より先へ進んでいる場合 (または未通知・相手なしの場合) だけ更新する。
             * 再送された DATA に載っている古い値は、循環を考慮した差の比較で無視する。
             */
            if (state != POTR_FLOW_SEND_LIMIT_UNLIMITED &&
                (state != POTR_FLOW_SEND_LIMIT_HELD ||
                 (int32_t)(send_limit - (uint32_t)(peer->flow_send_limit & 0xFFFFFFFFU)) > 0))
            {
                if (state == POTR_FLOW_SEND_LIMIT_UNNOTIFIED || state == POTR_FLOW_SEND_LIMIT_NO_PEER)
                {
                    potr_internal_optional_monotonic_time_set(&peer->flow_first_limit_at, now);
                }

                peer->flow_limit_received_at = now;
                peer->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | (uint64_t)send_limit;
                potr_internal_flow_control_peer_sync(ctx, peer);

                if (potr_internal_optional_monotonic_time_is_set(&peer->flow_limit_stalled_at) ||
                    peer->flow_deferred_entries != 0)
                {
                    potr_internal_send_queue_wake_flow(&ctx->send_queue);
                }
            }
        }
        else if (is_limit_notification == 0 &&
                 (peer->flow_send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK) == POTR_FLOW_SEND_LIMIT_NO_PEER)
        {
            uint32_t next_seq = read_next_seq(&peer->send_window, peer->send_window_mutex);

            peer->flow_send_limit = POTR_FLOW_SEND_LIMIT_UNNOTIFIED | (uint64_t)next_seq;
            peer->flow_limit_received_at = now;
            potr_internal_optional_monotonic_time_clear(&peer->flow_limit_stalled_at);
            potr_internal_optional_monotonic_time_clear(&peer->flow_query_next_at);
            peer->flow_query_interval = cplat_timespan_zero();
            potr_internal_flow_control_peer_sync(ctx, peer);
            potr_internal_flow_control_send_query(ctx, peer);
        }

        return;
    }

    /*
     * 時刻を書いてから状態を読む。この順序と期限切れ側の再確認を逐次一貫にして、
     * 期限切れ側が新時刻を見なければ、受信側が「相手なし」を見て復帰することを保証する。
     * 通知を受けるロックは、進んだ相乗り上限の反映と「相手なし」からの復帰にだけ使う。
     */
    (void)potr_internal_monotonic_atomic_time_store(&ctx->flow_last_packet_at, now);

    if (is_piggyback_limit != 0)
    {
        uint32_t send_limit = pkt->ack_num;
        uint64_t current = cplat_atomic_load_u64(&ctx->flow_send_limit, CPLAT_MEMORY_ORDER_SEQ_CST);

        if ((current & POTR_FLOW_SEND_LIMIT_STATE_MASK) != POTR_FLOW_SEND_LIMIT_UNLIMITED &&
            ((current & POTR_FLOW_SEND_LIMIT_STATE_MASK) != POTR_FLOW_SEND_LIMIT_HELD ||
             (int32_t)(send_limit - (uint32_t)current) > 0))
        {
            int updated = 0;

            cplat_local_lock_lock(ctx->flow_limit_mutex, cplat_timespan_infinity());
            current = cplat_atomic_load_u64(&ctx->flow_send_limit, CPLAT_MEMORY_ORDER_SEQ_CST);

            for (;;)
            {
                uint64_t state = current & POTR_FLOW_SEND_LIMIT_STATE_MASK;

                if (state == POTR_FLOW_SEND_LIMIT_UNLIMITED ||
                    (state == POTR_FLOW_SEND_LIMIT_HELD && (int32_t)(send_limit - (uint32_t)current) <= 0))
                {
                    break;
                }

                if (state == POTR_FLOW_SEND_LIMIT_UNNOTIFIED || state == POTR_FLOW_SEND_LIMIT_NO_PEER)
                {
                    (void)potr_internal_atomic_optional_monotonic_time_store(
                        &ctx->flow_first_limit_at, potr_internal_optional_monotonic_time_some(now));
                }

                (void)potr_internal_monotonic_atomic_time_store(&ctx->flow_limit_received_at, now);

                if (cplat_atomic_compare_exchange_u64(&ctx->flow_send_limit, &current,
                                                      POTR_FLOW_SEND_LIMIT_HELD | (uint64_t)send_limit,
                                                      CPLAT_MEMORY_ORDER_SEQ_CST) != 0)
                {
                    updated = 1;
                    break;
                }
            }

            cplat_local_lock_unlock(ctx->flow_limit_mutex);

            if (updated != 0)
            {
                potr_internal_send_queue_wake_flow(&ctx->send_queue);
            }
        }

        return;
    }

    /*
     * 受信のたびに send_window_mutex を取得して送信スレッドと競合しないよう、
     * 「相手なし」の場合だけ通番を読む。読んだ後に状態が変わった場合は、比較交換が失敗して何もしない。
     */
    if (is_limit_notification == 0 && (cplat_atomic_load_u64(&ctx->flow_send_limit, CPLAT_MEMORY_ORDER_SEQ_CST) &
                                       POTR_FLOW_SEND_LIMIT_STATE_MASK) == POTR_FLOW_SEND_LIMIT_NO_PEER)
    {
        uint64_t expected = POTR_FLOW_SEND_LIMIT_NO_PEER;
        uint32_t next_seq = read_next_seq(&ctx->send_window, ctx->send_window_mutex);

        int updated;

        /* send_window_mutex は解放済み。flow_limit_mutex の内側でほかのロックを取得しない。 */
        cplat_local_lock_lock(ctx->flow_limit_mutex, cplat_timespan_infinity());
        updated = cplat_atomic_compare_exchange_u64(&ctx->flow_send_limit, &expected,
                                                    POTR_FLOW_SEND_LIMIT_UNNOTIFIED | (uint64_t)next_seq,
                                                    CPLAT_MEMORY_ORDER_SEQ_CST);
        if (updated != 0)
        {
            (void)potr_internal_monotonic_atomic_time_store(&ctx->flow_limit_received_at, now);
        }

        cplat_local_lock_unlock(ctx->flow_limit_mutex);

        if (updated != 0)
        {
            potr_internal_flow_control_send_query(ctx, NULL);
        }
    }
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_flow_control_piggyback_limit(potr_context *ctx, potr_peer_id peer_id, uint32_t *send_limit)
{
    struct potr_internal_flow_control *fc;
    flow_account *account;
    int held = 0;

    if (send_limit == NULL)
    {
        return 0;
    }

    *send_limit = 0U;

    /* 相乗りは unicast_bidir と unicast_bidir_n1 で送出上限を使う受信側だけが行う。対象外ではロックを取らない。 */
    if (ctx == NULL || ctx->flow_control == NULL || !is_bidirectional_udp_type(ctx->service.type) ||
        is_unlimited_mode(ctx->flow_control))
    {
        return 0;
    }

    fc = ctx->flow_control;
    cplat_local_lock_lock(fc->mutex, cplat_timespan_infinity());
    account = find_account(ctx, fc, peer_id, 0);

    /* 送出上限をまだ計算していない相手と、容量超過で受信を再開しない相手には相乗りしない。 */
    if (account != NULL && account->has_next_seq != 0 && account->refused == 0)
    {
        uint32_t limit = account->next_seq + send_allowance(ctx, fc, account);

        *send_limit = limit;
        account->reserved_limit = limit;
        account->reserved = 1;
        held = 1;
    }

    cplat_local_lock_unlock(fc->mutex);

    return held;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_flow_control_piggyback_complete(potr_context *ctx, potr_peer_id peer_id, uint32_t send_limit,
                                                   int sent)
{
    struct potr_internal_flow_control *fc = ctx->flow_control;
    flow_account *account;

    if (fc == NULL)
    {
        return;
    }

    cplat_local_lock_lock(fc->mutex, cplat_timespan_infinity());
    account = find_account(ctx, fc, peer_id, 0);
    if (account != NULL && account->reserved != 0 && account->reserved_limit == send_limit)
    {
        account->reserved = 0;

        if (sent == 0)
        {
            fc->turn_grant_retry = 1;
        }

        if (sent != 0 && account->has_next_seq != 0 && account->refused == 0 &&
            (account->notified == 0 || (int32_t)(send_limit - account->notified_limit) >= 0))
        {
            /* 送出の間に、受信スレッドがより先の上限を知らせていた場合は、その記録を保つ。 */
            record_notified(ctx, fc, account, send_limit);
        }
    }

    cplat_local_lock_unlock(fc->mutex);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_flow_control_suppressed(potr_context *ctx, cplat_monotonic_time now, cplat_timespan *wait,
                                          uint32_t *allowance)
{
    potr_internal_optional_monotonic_time until = potr_internal_optional_monotonic_time_none();
    cplat_timespan zero_span = {0, 0};
    cplat_timespan retry_wait = {0, 0};
    uint32_t initial_width;
    uint32_t next_seq;
    int order = 0;

    if (ctx == NULL || wait == NULL || allowance == NULL)
    {
        return 0;
    }

    *wait = zero_span;
    *allowance = UINT32_MAX;
    initial_width = flow_initial_width(ctx->service.type, (uint32_t)ctx->global.window_size);

    if (ctx->is_multi_peer || is_raw_type(ctx->service.type))
    {
        return 0;
    }

    /*
     * TCP では、close の開始後は抑制を無視し、送信キューに残っている DATA を送出する。経路が背圧で送信を抑えるためである。
     * UDP では、無視すると相手の受信バッファーと自局の控えを超えて送るため、close の開始後も同じ判定を行う。
     */
    if (is_tcp_type(ctx->service.type) && cplat_atomic_load_i32(&ctx->close_requested, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        potr_internal_optional_monotonic_time_clear(&ctx->flow_query_next_at);
        ctx->flow_query_interval = zero_span;
        return 0;
    }

    if (is_oneway_udp_type(ctx->service.type))
    {
        size_t tracked = 0U;
        int suppressed;

        if (ctx->service.type == POTR_TYPE_UNICAST)
        {
            uint64_t send_limit = cplat_atomic_load_u64(&ctx->flow_send_limit, CPLAT_MEMORY_ORDER_SEQ_CST);
            uint64_t state = send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK;
            int pending = cplat_atomic_load_i32(&ctx->flow_request_pending, CPLAT_MEMORY_ORDER_ACQUIRE);

            if (pending == 0 && (state == POTR_FLOW_SEND_LIMIT_UNLIMITED || state == POTR_FLOW_SEND_LIMIT_NO_PEER))
            {
                potr_internal_optional_monotonic_time_clear(&ctx->flow_query_next_at);
                ctx->flow_query_interval = zero_span;
                return 0;
            }

            if (pending != 0)
            {
                potr_internal_optional_monotonic_time receiver_until = potr_internal_optional_monotonic_time_none();
                cplat_atomic_store_i32(&ctx->flow_request_pending, 0, CPLAT_MEMORY_ORDER_RELEASE);
                next_seq = read_next_seq(&ctx->send_window, ctx->send_window_mutex);
                ctx->flow_receiver_limit_stalled = 0;
                suppressed =
                    potr_internal_receiver_flow_suppressed(ctx, now, next_seq, &tracked, &receiver_until, allowance);

                if (tracked != 0U)
                {
                    cplat_atomic_store_i32(&ctx->flow_request_pending, 1, CPLAT_MEMORY_ORDER_RELEASE);
                }

                if (suppressed != 0 &&
                    (ctx->flow_receiver_limit_stalled != 0 || type_uses_shared_destination(ctx->service.type)))
                {
                    until = earlier_monotonic_time(receiver_until, advance_query_timer(ctx, NULL, now, next_seq));
                }
                else
                {
                    potr_internal_optional_monotonic_time_clear(&ctx->flow_query_next_at);
                    ctx->flow_query_interval = zero_span;
                }

                if (suppressed == 0)
                {
                    return 0;
                }
            }
            else
            {
                cplat_monotonic_time received_at = {0, 0};
                cplat_monotonic_time last_packet_at = {0, 0};
                potr_internal_optional_monotonic_time activity_at = potr_internal_optional_monotonic_time_none();
                cplat_monotonic_time limit_until = {0, 0};
                potr_internal_send_limit_state limit_state;

                (void)potr_internal_monotonic_atomic_time_load(&ctx->flow_limit_received_at, &received_at);
                (void)potr_internal_monotonic_atomic_time_load(&ctx->flow_last_packet_at, &last_packet_at);

                if (state != POTR_FLOW_SEND_LIMIT_UNNOTIFIED)
                {
                    potr_internal_optional_monotonic_time_set(&activity_at,
                                                              later_monotonic_time(received_at, last_packet_at));
                }

                next_seq = read_next_seq(&ctx->send_window, ctx->send_window_mutex);
                limit_state =
                    flow_send_limit_judge(send_limit, initial_width, activity_at, &ctx->flow_limit_stalled_at, next_seq,
                                          now, ctx->flow_control_config.request_lifetime, &limit_until, allowance);
                if (limit_state == POTR_SEND_LIMIT_EXPIRED)
                {
                    if (!expire_limit_if_unchanged(ctx, send_limit, received_at, last_packet_at))
                    {
                        (void)cplat_timespan_from_milliseconds((int64_t)POTR_INTERNAL_FLOW_RECHECK_MS, &retry_wait);
                        *wait = retry_wait;
                        return 1;
                    }

                    potr_internal_optional_monotonic_time_clear(&ctx->flow_limit_stalled_at);
                    potr_internal_optional_monotonic_time_clear(&ctx->flow_query_next_at);
                    ctx->flow_query_interval = zero_span;
                    *allowance = UINT32_MAX;
                    return 0;
                }

                if (limit_state != POTR_SEND_LIMIT_REACHED)
                {
                    potr_internal_optional_monotonic_time_clear(&ctx->flow_query_next_at);
                    ctx->flow_query_interval = zero_span;
                    return 0;
                }

                until = earlier_monotonic_time(potr_internal_optional_monotonic_time_some(limit_until),
                                               advance_query_timer(ctx, NULL, now, next_seq));
            }
        }
        else
        {
            potr_internal_optional_monotonic_time receiver_until = potr_internal_optional_monotonic_time_none();

            if (cplat_atomic_load_i32(&ctx->flow_request_pending, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
            {
                potr_internal_optional_monotonic_time_clear(&ctx->flow_query_next_at);
                ctx->flow_query_interval = zero_span;
                return 0;
            }

            cplat_atomic_store_i32(&ctx->flow_request_pending, 0, CPLAT_MEMORY_ORDER_RELEASE);
            next_seq = read_next_seq(&ctx->send_window, ctx->send_window_mutex);
            ctx->flow_receiver_limit_stalled = 0;
            suppressed =
                potr_internal_receiver_flow_suppressed(ctx, now, next_seq, &tracked, &receiver_until, allowance);

            if (tracked != 0U)
            {
                cplat_atomic_store_i32(&ctx->flow_request_pending, 1, CPLAT_MEMORY_ORDER_RELEASE);
            }

            if (suppressed != 0 &&
                (ctx->flow_receiver_limit_stalled != 0 || type_uses_shared_destination(ctx->service.type)))
            {
                until = earlier_monotonic_time(receiver_until, advance_query_timer(ctx, NULL, now, next_seq));
            }
            else
            {
                potr_internal_optional_monotonic_time_clear(&ctx->flow_query_next_at);
                ctx->flow_query_interval = zero_span;
            }

            if (suppressed == 0)
            {
                return 0;
            }
        }
    }
    else
    {
        potr_internal_optional_monotonic_time expire_at = potr_internal_optional_monotonic_time_none();
        cplat_monotonic_time received_at = {0, 0};
        cplat_monotonic_time last_packet_at = {0, 0};
        potr_internal_optional_monotonic_time activity_at = potr_internal_optional_monotonic_time_none();
        cplat_monotonic_time limit_until = {0, 0};
        potr_internal_optional_monotonic_time idle_since = ctx->flow_last_data_send_at;
        cplat_monotonic_time idle_deadline = {0, 0};
        uint64_t send_limit = cplat_atomic_load_u64(&ctx->flow_send_limit, CPLAT_MEMORY_ORDER_SEQ_CST);
        potr_internal_send_limit_state limit_state;
        int request_valid;
        int udp_query = is_bidirectional_udp_type(ctx->service.type);

        (void)potr_internal_atomic_optional_monotonic_time_load(&ctx->flow_request_expire_at, &expire_at);
        (void)potr_internal_monotonic_atomic_time_load(&ctx->flow_limit_received_at, &received_at);
        request_valid = potr_internal_optional_monotonic_time_is_set(&expire_at) &&
                        cplat_monotonic_time_compare(&expire_at.value, &now, &order) == CPLAT_OK && order > 0;

        if (potr_internal_optional_monotonic_time_is_set(&expire_at) && request_valid == 0)
        {
            request_valid = refresh_request(ctx, now, &expire_at);
        }

        potr_internal_optional_monotonic_time_set(&activity_at, received_at);

        if (udp_query)
        {
            (void)potr_internal_monotonic_atomic_time_load(&ctx->flow_last_packet_at, &last_packet_at);
            potr_internal_optional_monotonic_time_set(&activity_at, later_monotonic_time(received_at, last_packet_at));
        }
        else
        {
            last_packet_at = received_at;
        }

        next_seq = read_next_seq(&ctx->send_window, ctx->send_window_mutex);

        /* UDP では、送信が途切れた許可を「次の通番 + 初期の幅」まで縮めます。 */
        if (!potr_internal_optional_monotonic_time_is_set(&idle_since))
        {
            (void)potr_internal_atomic_optional_monotonic_time_load(&ctx->flow_first_limit_at, &idle_since);
        }

        if (udp_query && potr_internal_optional_monotonic_time_is_set(&idle_since) &&
            cplat_monotonic_time_add_timespan(&idle_since.value, &ctx->flow_control_config.request_lifetime,
                                              &idle_deadline) == CPLAT_OK &&
            cplat_monotonic_time_compare(&now, &idle_deadline, &order) == CPLAT_OK && order >= 0)
        {
            cplat_local_lock_lock(ctx->flow_limit_mutex, cplat_timespan_infinity());
            send_limit = cplat_atomic_load_u64(&ctx->flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);

            if (!potr_internal_optional_monotonic_time_is_set(&ctx->flow_last_data_send_at))
            {
                (void)potr_internal_atomic_optional_monotonic_time_load(&ctx->flow_first_limit_at, &idle_since);
            }
            else
            {
                idle_since = ctx->flow_last_data_send_at;
            }

            if (potr_internal_optional_monotonic_time_is_set(&idle_since) &&
                cplat_monotonic_time_add_timespan(&idle_since.value, &ctx->flow_control_config.request_lifetime,
                                                  &idle_deadline) == CPLAT_OK &&
                cplat_monotonic_time_compare(&now, &idle_deadline, &order) == CPLAT_OK && order >= 0)
            {
                send_limit = flow_send_limit_clamp_initial(send_limit, next_seq, initial_width);
                cplat_atomic_store_u64(&ctx->flow_send_limit, send_limit, CPLAT_MEMORY_ORDER_RELEASE);
            }

            cplat_local_lock_unlock(ctx->flow_limit_mutex);
        }

        if (udp_query && (send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK) == POTR_FLOW_SEND_LIMIT_UNNOTIFIED)
        {
            potr_internal_optional_monotonic_time_clear(&activity_at);
        }

        limit_state =
            flow_send_limit_judge(send_limit, initial_width, activity_at, &ctx->flow_limit_stalled_at, next_seq, now,
                                  ctx->flow_control_config.request_lifetime, &limit_until, allowance);

        if (limit_state == POTR_SEND_LIMIT_EXPIRED && udp_query)
        {
            if (!expire_limit_if_unchanged(ctx, send_limit, received_at, last_packet_at))
            {
                (void)cplat_timespan_from_milliseconds((int64_t)POTR_INTERNAL_FLOW_RECHECK_MS, &retry_wait);
                *wait = retry_wait;
                return 1;
            }

            potr_internal_optional_monotonic_time_clear(&ctx->flow_limit_stalled_at);
        }

        if (limit_state != POTR_SEND_LIMIT_REACHED)
        {
            potr_internal_optional_monotonic_time_clear(&ctx->flow_query_next_at);
            ctx->flow_query_interval = zero_span;
        }

        if (request_valid == 0 && limit_state != POTR_SEND_LIMIT_REACHED)
        {
            return 0;
        }

        if (cplat_atomic_load_i32(&ctx->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
        {
            cplat_local_lock_lock(ctx->flow_limit_mutex, cplat_timespan_infinity());
            potr_internal_flow_control_request_set_locked(ctx, potr_internal_optional_monotonic_time_none(), 0U);
            cplat_atomic_store_u64(&ctx->flow_send_limit, POTR_FLOW_SEND_LIMIT_NO_PEER, CPLAT_MEMORY_ORDER_RELEASE);
            cplat_local_lock_unlock(ctx->flow_limit_mutex);
            potr_internal_optional_monotonic_time_clear(&ctx->flow_limit_stalled_at);
            potr_internal_optional_monotonic_time_clear(&ctx->flow_query_next_at);
            ctx->flow_query_interval = zero_span;
            *allowance = UINT32_MAX;
            return 0;
        }

        if (request_valid != 0)
        {
            until = expire_at;
        }

        if (limit_state == POTR_SEND_LIMIT_REACHED)
        {
            until = earlier_monotonic_time(until, potr_internal_optional_monotonic_time_some(limit_until));

            if (udp_query)
            {
                until = earlier_monotonic_time(until, advance_query_timer(ctx, NULL, now, next_seq));
            }
        }
    }

    *wait = recheck_wait(now, until);

    return 1;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_flow_control_peer_state(potr_context *ctx, potr_peer_id peer_id, cplat_monotonic_time now,
                                          int *deferred, uint32_t *allowance)
{
    potr_internal_peer_context *peer;
    int suppressed = 0;

    if (allowance != NULL)
    {
        *allowance = UINT32_MAX;
    }

    if (ctx == NULL || deferred == NULL)
    {
        return 0;
    }

    *deferred = 0;

    if (!ctx->is_multi_peer)
    {
        return 0;
    }

    if (allowance == NULL && potr_internal_flow_peer_ready_cache_contains(ctx, peer_id, now))
    {
        return 0;
    }

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
    peer = potr_internal_peer_find_by_id(ctx, peer_id);

    /* close の開始後も、相手の受信バッファーと自局の控えを超えて送らないよう、同じ判定を行う。 */
    if (peer != NULL)
    {
        suppressed = peer_state_locked(ctx, peer, now, 1, allowance);
    }

    if (peer != NULL)
    {
        *deferred = peer->flow_deferred_entries;
    }

    cplat_local_lock_unlock(ctx->peers_mutex);

    return suppressed;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_flow_control_peer_mark_blocking(potr_context *ctx, potr_peer_id peer_id, cplat_monotonic_time now)
{
    potr_internal_peer_context *peer;
    cplat_timespan zero_span = {0, 0};

    if (ctx == NULL || !ctx->is_multi_peer || ctx->peers_mutex == NULL)
    {
        return;
    }

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
    peer = potr_internal_peer_find_by_id(ctx, peer_id);
    if (peer != NULL && peer->active && cplat_atomic_load_i32(&peer->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) != 0 &&
        peer->flow_blocking == 0)
    {
        if (cplat_atomic_load_i32(&ctx->flow_blocking_peers, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
        {
            int i;

            /* 最初の妨げの時点を、積算区間の開始状態として全ピアについて記録する。 */
            for (i = 0; i < ctx->max_peers; i++)
            {
                potr_internal_peer_context *other = &ctx->peers[i];

                other->flow_last_stall = POTR_FLOW_STALL_NONE;

                if (other->active && cplat_atomic_load_i32(&other->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
                {
                    other->flow_last_stall = peer_stall_locked(ctx, other, now);
                }
            }
        }

        peer->flow_blocking = 1;
        peer->flow_stall_accum = zero_span;
        potr_internal_optional_monotonic_time_set(&peer->flow_stall_last_at, now);

        /* 加算前の値は使わないため、戻り値は明示的に破棄する。 */
        (void)cplat_atomic_fetch_add_i32(&ctx->flow_blocking_peers, 1, CPLAT_MEMORY_ORDER_RELEASE);
    }

    cplat_local_lock_unlock(ctx->peers_mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_flow_control_note_queue_full(potr_context *ctx, potr_internal_optional_monotonic_time now)
{
    if (ctx == NULL || !ctx->is_multi_peer || !potr_internal_optional_monotonic_time_is_set(&now) ||
        ctx->peers_mutex == NULL || cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity()) != CPLAT_OK)
    {
        return;
    }

    if (cplat_atomic_load_i32(&ctx->flow_queue_full_pending, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        ctx->flow_queue_full_at = now;
        cplat_atomic_store_i32(&ctx->flow_queue_full_pending, 1, CPLAT_MEMORY_ORDER_RELEASE);
    }

    cplat_local_lock_unlock(ctx->peers_mutex);
}

/* Doxygen コメントは、宣言に記載 */

size_t potr_internal_flow_control_collect_slow_peers_locked(potr_context *ctx, cplat_monotonic_time now,
                                                            potr_peer_id *out_peers, cplat_timespan *out_accum,
                                                            size_t max_out,
                                                            potr_internal_optional_monotonic_time *next_check)
{
    potr_internal_optional_monotonic_time full_at = potr_internal_optional_monotonic_time_none();
    potr_internal_optional_monotonic_time earliest = potr_internal_optional_monotonic_time_none();
    cplat_monotonic_time recheck_at = {0, 0};
    cplat_timespan grace = ctx != NULL ? ctx->flow_control_config.grace : cplat_timespan_zero();
    cplat_timespan recheck_span = {0, (int64_t)POTR_INTERNAL_FLOW_RECHECK_MS * INT64_C(1000000)};
    cplat_timespan elapsed = {0, 0};
    cplat_timespan remaining = {0, 0};
    cplat_timespan zero_span = {0, 0};
    size_t connected_count = 0U;
    size_t stopping_count = 0U;
    size_t previous_stopping_count = 0U;
    size_t limit;
    size_t count = 0U;
    int order = 0;
    int compare = 0;
    int i;

    if (next_check != NULL)
    {
        potr_internal_optional_monotonic_time_clear(next_check);
    }

    if (ctx == NULL || !ctx->is_multi_peer || ctx->peers == NULL ||
        cplat_atomic_load_i32(&ctx->close_requested, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        return 0U;
    }

    if (cplat_timespan_is_zero(grace))
    {
        (void)cplat_timespan_from_milliseconds((int64_t)POTR_DEFAULT_FLOW_CONTROL_GRACE_MS, &grace);
    }

    if (cplat_atomic_load_i32(&ctx->flow_queue_full_pending, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        full_at = ctx->flow_queue_full_at;
    }

    cplat_atomic_store_i32(&ctx->flow_queue_full_pending, 0, CPLAT_MEMORY_ORDER_RELEASE);
    potr_internal_optional_monotonic_time_clear(&ctx->flow_queue_full_at);

    if (!potr_internal_optional_monotonic_time_is_set(&full_at) &&
        cplat_atomic_load_i32(&ctx->flow_blocking_peers, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        return 0U;
    }

    for (i = 0; i < ctx->max_peers; i++)
    {
        potr_internal_peer_context *peer = &ctx->peers[i];
        if (!peer->active || cplat_atomic_load_i32(&peer->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
        {
            continue;
        }

        connected_count++;

        if (peer->flow_last_stall == POTR_FLOW_STALL_COUNTED)
        {
            previous_stopping_count++;
        }

        if (peer_stall_locked(ctx, peer, now) == POTR_FLOW_STALL_COUNTED)
        {
            stopping_count++;
        }
    }

    limit = flow_excluded_limit(connected_count, ctx->flow_control_config.excluded_receiver_count,
                                ctx->flow_control_config.excluded_receiver_percent);

    for (i = 0; i < ctx->max_peers; i++)
    {
        potr_internal_peer_context *peer = &ctx->peers[i];
        potr_internal_flow_stall_kind stall;

        if (!peer->active || cplat_atomic_load_i32(&peer->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
        {
            continue;
        }

        stall = peer_stall_locked(ctx, peer, now);
        if (potr_internal_optional_monotonic_time_is_set(&full_at) && peer->flow_deferred_entries > 0 &&
            stall != POTR_FLOW_STALL_NONE && peer->flow_blocking == 0)
        {
            cplat_monotonic_time since = full_at.value;

            if (potr_internal_optional_monotonic_time_is_set(&peer->flow_deferred_since_at))
            {
                since = later_monotonic_time(full_at.value, peer->flow_deferred_since_at.value);
            }

            if (cplat_monotonic_time_compare(&since, &now, &order) == CPLAT_OK && order > 0)
            {
                since = now;
            }

            peer->flow_blocking = 1;
            peer->flow_stall_accum = zero_span;
            potr_internal_optional_monotonic_time_set(&peer->flow_stall_last_at, since);
            peer->flow_last_stall = stall;
            (void)cplat_atomic_fetch_add_i32(&ctx->flow_blocking_peers, 1, CPLAT_MEMORY_ORDER_RELEASE);
        }

        if (peer->flow_blocking != 0)
        {
            elapsed = zero_span;

            if (potr_internal_optional_monotonic_time_is_set(&peer->flow_stall_last_at))
            {
                if (cplat_monotonic_time_difference(&now, &peer->flow_stall_last_at.value, &elapsed) != CPLAT_OK)
                {
                    elapsed = zero_span;
                }
            }

            /*
             * 通信記録だけを理由とする要求で止まっていた区間は、加算も減算もしない。
             * 全体が遅い区間は、1 個のピアのための停止ではないため減算する。
             */
            if (peer->flow_last_stall != POTR_FLOW_STALL_HELD)
            {
                peer->flow_stall_accum = flow_stall_accum_update(peer->flow_stall_accum, elapsed,
                                                                 previous_stopping_count <= limit &&
                                                                     peer->flow_last_stall == POTR_FLOW_STALL_COUNTED);
            }

            potr_internal_optional_monotonic_time_set(&peer->flow_stall_last_at, now);

            if (stall == POTR_FLOW_STALL_NONE && cplat_timespan_is_zero(peer->flow_stall_accum))
            {
                potr_internal_flow_control_peer_clear_blocking(ctx, peer);
            }
        }

        peer->flow_last_stall = stall;
    }

    for (i = 0; i < ctx->max_peers; i++)
    {
        potr_internal_peer_context *peer = &ctx->peers[i];
        int counted;

        if (!peer->active || peer->flow_blocking == 0 ||
            cplat_atomic_load_i32(&peer->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
        {
            continue;
        }

        if (previous_stopping_count > limit || stopping_count > limit)
        {
            if (cplat_timespan_compare(&peer->flow_stall_accum, &grace, &compare) == CPLAT_OK && compare > 0)
            {
                peer->flow_stall_accum = grace;
            }

            if (cplat_monotonic_time_add_timespan(&now, &recheck_span, &recheck_at) == CPLAT_OK)
            {
                earliest = earlier_monotonic_time(earliest, potr_internal_optional_monotonic_time_some(recheck_at));
            }

            continue;
        }

        /* 通信記録だけを理由とする要求で止まっているピアは、積算が猶予時間に達していても切断しない。 */
        counted = peer_stall_locked(ctx, peer, now) == POTR_FLOW_STALL_COUNTED;
        if (counted != 0 && cplat_timespan_compare(&peer->flow_stall_accum, &grace, &compare) == CPLAT_OK &&
            compare >= 0)
        {
            if (out_peers != NULL && count < max_out)
            {
                out_peers[count] = peer->peer_id;

                if (out_accum != NULL)
                {
                    out_accum[count] = peer->flow_stall_accum;
                }

                count++;
            }

            continue;
        }

        if (counted != 0)
        {
            if (cplat_timespan_subtract(&grace, &peer->flow_stall_accum, &remaining) != CPLAT_OK ||
                cplat_monotonic_time_add_timespan(&now, &remaining, &recheck_at) != CPLAT_OK)
            {
                continue;
            }

            earliest = earlier_monotonic_time(earliest, potr_internal_optional_monotonic_time_some(recheck_at));
        }
        else if (cplat_monotonic_time_add_timespan(&now, &recheck_span, &recheck_at) == CPLAT_OK)
        {
            earliest = earlier_monotonic_time(earliest, potr_internal_optional_monotonic_time_some(recheck_at));
        }
    }

    if (next_check != NULL)
    {
        *next_check = earliest;
    }

    return count;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_flow_control_slow_peer_record_locked(potr_context *ctx, uint32_t session_id,
                                                        const cplat_utc_time *session_ts, cplat_monotonic_time now)
{
    cplat_timespan duration;
    potr_internal_slow_peer_reject_entry *same_slot = NULL;
    potr_internal_slow_peer_reject_entry *free_slot = NULL;
    potr_internal_slow_peer_reject_entry *oldest_slot = NULL;
    potr_internal_slow_peer_reject_entry *target;
    size_t i;
    size_t retain_limit;
    size_t connected_count = 0U;
    int peer_index;

    if (ctx == NULL || session_ts == NULL)
    {
        return;
    }

    duration = slow_peer_reject_duration(ctx);

    for (peer_index = 0; peer_index < ctx->max_peers && ctx->peers != NULL; peer_index++)
    {
        const potr_internal_peer_context *peer = &ctx->peers[peer_index];

        if (peer->active != 0 && cplat_atomic_load_i32(&peer->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
        {
            connected_count++;
        }
    }

    retain_limit = flow_excluded_limit(connected_count, ctx->flow_control_config.excluded_receiver_count,
                                       ctx->flow_control_config.excluded_receiver_percent);
    if (retain_limit < FLOW_SLOW_PEER_RETAIN_MIN)
    {
        retain_limit = FLOW_SLOW_PEER_RETAIN_MIN;
    }

    if (retain_limit > POTR_FLOW_SLOW_PEER_REJECT_MAX)
    {
        retain_limit = POTR_FLOW_SLOW_PEER_REJECT_MAX;
    }

    for (i = 0U; i < POTR_FLOW_SLOW_PEER_REJECT_MAX; i++)
    {
        potr_internal_slow_peer_reject_entry *entry = &ctx->flow_slow_rejected[i];

        if (entry->active == 0U)
        {
            if (free_slot == NULL)
            {
                free_slot = entry;
            }

            continue;
        }

        if (slow_peer_reject_expired(entry, now, duration))
        {
            slow_peer_reject_clear(ctx, entry);

            if (free_slot == NULL)
            {
                free_slot = entry;
            }

            continue;
        }

        if (entry->session_id == session_id && session_ts_compare(&entry->session_ts, session_ts) == 0)
        {
            same_slot = entry;
        }

        int order = 0;
        if (oldest_slot == NULL ||
            (cplat_monotonic_time_compare(&entry->disconnected_at, &oldest_slot->disconnected_at, &order) == CPLAT_OK &&
             (order < 0 || (order == 0 && entry->record_seq < oldest_slot->record_seq))))
        {
            oldest_slot = entry;
        }
    }

    if (same_slot != NULL)
    {
        target = same_slot;
    }
    else if (free_slot != NULL)
    {
        target = free_slot;
        ctx->flow_slow_rejected_count++;
    }
    else
    {
        target = oldest_slot;
    }

    target->session_id = session_id;
    target->session_ts = *session_ts;
    target->disconnected_at = now;
    target->record_seq = ++ctx->flow_slow_rejected_seq;
    target->active = 1U;
    target->drop_logged = 0U;

    while (ctx->flow_slow_rejected_count > retain_limit)
    {
        oldest_slot = NULL;

        for (i = 0U; i < POTR_FLOW_SLOW_PEER_REJECT_MAX; i++)
        {
            potr_internal_slow_peer_reject_entry *entry = &ctx->flow_slow_rejected[i];

            int order = 0;
            int earlier = oldest_slot == NULL;
            if (!earlier && cplat_monotonic_time_compare(&entry->disconnected_at, &oldest_slot->disconnected_at,
                                                         &order) == CPLAT_OK)
            {
                earlier = order < 0 || (order == 0 && entry->record_seq < oldest_slot->record_seq);
            }

            if (entry->active != 0U && earlier)
            {
                oldest_slot = entry;
            }
        }

        slow_peer_reject_clear(ctx, oldest_slot);
    }
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_flow_control_slow_peer_rejected_locked(potr_context *ctx, uint32_t session_id,
                                                         const cplat_utc_time *session_ts, cplat_monotonic_time now)
{
    cplat_timespan duration;
    size_t i;

    if (ctx == NULL || session_ts == NULL || ctx->flow_slow_rejected_count == 0U)
    {
        return 0;
    }

    duration = slow_peer_reject_duration(ctx);

    for (i = 0U; i < POTR_FLOW_SLOW_PEER_REJECT_MAX; i++)
    {
        potr_internal_slow_peer_reject_entry *entry = &ctx->flow_slow_rejected[i];

        if (entry->active == 0U)
        {
            continue;
        }

        if (slow_peer_reject_expired(entry, now, duration))
        {
            slow_peer_reject_clear(ctx, entry);
            continue;
        }

        if (entry->session_id == session_id && session_ts_compare(&entry->session_ts, session_ts) == 0)
        {
            if (entry->drop_logged == 0U)
            {
                cplat_timespan elapsed = {0, 0};
                cplat_timespan remaining = duration;
                int64_t remaining_ns = 0;

                if (cplat_monotonic_time_difference(&now, &entry->disconnected_at, &elapsed) == CPLAT_OK &&
                    cplat_timespan_subtract(&duration, &elapsed, &remaining) == CPLAT_OK)
                {
                    (void)cplat_timespan_to_nanoseconds(&remaining, &remaining_ns);
                }

                entry->drop_logged = 1U;
                POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                           "recv[service_id=%" PRId64 "]: ignoring packets from disconnected slow peer session=%u "
                           "(remaining=%" PRId64 "ns)",
                           ctx->service.service_id, session_id, remaining_ns);
            }

            return 1;
        }
    }

    return 0;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_flow_control_report_limit(potr_context *ctx, uint32_t *send_limit, uint32_t *max_allowance)
{
    struct potr_internal_flow_control *fc;
    flow_account *account;
    int held = 0;

    if (send_limit != NULL)
    {
        *send_limit = 0U;
    }

    if (max_allowance != NULL)
    {
        *max_allowance = 0U;
    }

    if (send_limit == NULL || max_allowance == NULL)
    {
        return 0;
    }

    /* 送出上限を使わない受信側は、送出上限を持たない。 */
    if (ctx == NULL || ctx->flow_control == NULL || ctx->is_multi_peer || is_unlimited_mode(ctx->flow_control))
    {
        return 0;
    }

    fc = ctx->flow_control;
    cplat_local_lock_lock(fc->mutex, cplat_timespan_infinity());
    account = &fc->service;

    /* 送信者をまだ採用していない受信側と、容量超過で受信を再開しない受信側は、送出上限を持たない。 */
    if (account->has_next_seq != 0 && account->refused == 0)
    {
        *send_limit = account->next_seq + send_allowance(ctx, fc, account);
        *max_allowance = report_max_allowance(fc, account);
        held = 1;
    }

    cplat_local_lock_unlock(fc->mutex);

    return held;
}

/*
 * ソケットから OS の受信バッファーの大きさを取得する。取得できない場合と、値が 0 の場合は POTR_ERR_IO を返す。
 * Linux の取得値は、管理情報の分を含み、受信したパケットを確保済みの領域の大きさで数える。
 * 取得値は cplat_socket_get_receive_buffer_size() が補正せずに返す。
 */
static int get_receive_buffer_size(cplat_socket receive_socket, uint64_t *size)
{
    size_t value = 0U;

    if (cplat_socket_get_receive_buffer_size(receive_socket, &value, NULL) != CPLAT_OK || value == 0U)
    {
        return POTR_ERR_IO;
    }

    *size = (uint64_t)value;

    return POTR_OK;
}

/*
 * 受信に使う全経路のソケットから OS の受信バッファーの大きさを取得し、最も小さい値を返す。
 * いずれかの経路で取得できなかった場合と、有効なソケットがない場合は、警告を記録して POTR_ERR_IO を返す。
 */
static int query_receive_buffer_size(const potr_context *ctx, uint64_t *size)
{
    uint64_t smallest = 0U;
    int found = 0;
    int i;

    for (i = 0; i < ctx->n_path; i++)
    {
        uint64_t path_size = 0U;

        if (ctx->sock[i] == CPLAT_INVALID_SOCKET)
        {
            continue;
        }

        if (get_receive_buffer_size(ctx->sock[i], &path_size) != POTR_OK)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                       "flow_control[service_id=%" PRId64 "]: path=%d cannot get SO_RCVBUF,"
                       " send limit by OS receive buffer is not used",
                       ctx->service.service_id, i);
            return POTR_ERR_IO;
        }

        if (!found || path_size < smallest)
        {
            smallest = path_size;
            found = 1;
        }
    }

    if (!found)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "flow_control[service_id=%" PRId64 "]: no socket to get SO_RCVBUF,"
                   " send limit by OS receive buffer is not used",
                   ctx->service.service_id);
        return POTR_ERR_IO;
    }

    *size = smallest;

    return POTR_OK;
}

/*
 * 送出上限を使わない場合 (容量が 0 で、OS の受信バッファーに基づく送出上限も使わない) でも、
 * 状態が「上限なし」のフロー制御パケットを送出する受信側かどうかを返す。
 * 再送を行う UDP は、控えの数による送出上限を必ず使うため、対象外とする。RAW 系と片方向送信者も対象外とする。
 */
static int is_unlimited_receiver(const potr_context *ctx)
{
    return is_tcp_type(ctx->service.type) &&
           (is_bidirectional_type(ctx->service.type) || ctx->role == POTR_ROLE_RECEIVER);
}

/*
 * 資源が送出上限を使わない受信側かどうかを返す。「上限なし」を知らせる TCP と、通信記録による要求のためだけに資源を持つ
 * multicast と broadcast の受信者が当てはまる。判定に使う 3 つの項目は開始後は不変である。
 */
static int is_unlimited_mode(const struct potr_internal_flow_control *fc)
{
    return fc->capacity == 0U && fc->receive_buffer_used == 0 && fc->window_size == 0U;
}

/* 受信側の資源を確保する。すべての項目を 0 とし、排他だけを作る。確保できない場合は NULL を返す。 */
static struct potr_internal_flow_control *create_resource(void)
{
    struct potr_internal_flow_control *fc =
        (struct potr_internal_flow_control *)cplat_calloc(1U, sizeof(struct potr_internal_flow_control));

    if (fc != NULL && cplat_local_lock_create(&fc->mutex) != CPLAT_OK)
    {
        cplat_free(fc);
        fc = NULL;
    }

    return fc;
}

/* 受信側の資源と、相手の記録をすべて解放する。 */
static void free_resource(struct potr_internal_flow_control *fc)
{
    flow_account *account = fc->accounts;

    while (account != NULL)
    {
        flow_account *next = account->next;

        cplat_free(account);
        account = next;
    }

    cplat_local_lock_dispose(fc->mutex);
    cplat_free(fc);
}

/*
 * 通信記録による要求のためだけに使う資源を確保する。トレースのスレッドが、記録を始める前に呼ぶ。
 * セッション コンテキストを参照しない。項目は、資源を受け取った受信スレッドが設定する。
 */
static void *create_trace_resource(void)
{
    return create_resource();
}

/* 受信スレッドが受け取らなかった資源を解放する。トレースのスレッドが、記録を止めるときに呼ぶ。 */
static void destroy_trace_resource(void *resource)
{
    if (resource != NULL)
    {
        free_resource((struct potr_internal_flow_control *)resource);
    }
}

/*
 * 相手への抑制の要求の理由 (POTR_FLOW_CONTROL_REASON_*) を返す。要求中でない場合は 0 を返す。
 * 通信記録を理由とする要求は、すべての相手へ送る。ただし、容量の超過で切断し、要求をやめた相手は除く。
 * fc->mutex を保持して呼ぶ。
 */
static uint8_t request_reasons(const struct potr_internal_flow_control *fc, const flow_account *account)
{
    uint8_t reasons = 0U;

    if (account->capacity_requesting != 0)
    {
        reasons = (uint8_t)(reasons | POTR_FLOW_CONTROL_REASON_CAPACITY);
    }

    if (fc->trace_requesting != 0 && (account->refused == 0 || account->capacity_requesting != 0))
    {
        reasons = (uint8_t)(reasons | POTR_FLOW_CONTROL_REASON_TRACE);
    }

    return reasons;
}

/* 抑制を要求中か (理由が 1 つでもあるか) を返す。fc->mutex を保持して呼ぶ。 */
static int is_requesting(const struct potr_internal_flow_control *fc, const flow_account *account)
{
    return request_reasons(fc, account) != 0U;
}

/* 送信中のピア数から外す。fc->mutex を保持して呼ぶ。 */
static void clear_sending_active(struct potr_internal_flow_control *fc, flow_account *account)
{
    if (account->sending_active != 0)
    {
        account->sending_active = 0;

        if (fc->active_sender_count > 0U)
        {
            fc->active_sender_count--;
        }
    }
}

/* 相手の占有量の記録を探す。N:1 モードで見つからず create が非 0 の場合は末尾へ作成する (管理表の順を保つため)。fc->mutex を保持して呼ぶ。 */
static flow_account *find_account(const potr_context *ctx, struct potr_internal_flow_control *fc, potr_peer_id peer_id,
                                  int create)
{
    flow_account **link;
    flow_account *account;

    if (!ctx->is_multi_peer)
    {
        return &fc->service;
    }

    link = &fc->accounts;
    while (*link != NULL)
    {
        if ((*link)->peer_id == peer_id)
        {
            return *link;
        }

        link = &(*link)->next;
    }

    if (create == 0)
    {
        return NULL;
    }

    account = (flow_account *)cplat_calloc(1U, sizeof(*account));
    if (account != NULL)
    {
        account->peer_id = peer_id;
        account->packet_payload = received_packet_payload(ctx, peer_id);
        *link = account;
    }

    return account;
}

/* 占有量が 0 になった N:1 モードの相手の記録を解放する。fc->mutex を保持して呼ぶ。 */
static void remove_account(struct potr_internal_flow_control *fc, flow_account *target)
{
    flow_account **link = &fc->accounts;

    while (*link != NULL)
    {
        if (*link == target)
        {
            clear_sending_active(fc, target);
            *link = target->next;
            cplat_free(target);
            return;
        }

        link = &(*link)->next;
    }
}

/*
 * N:1 モード以外の UDP の返送先を、受信スレッドが学習した値から更新する。
 * 学習した値は受信スレッドが所有するため、通知スレッドは fc->reply の写しだけを使う。
 * 受信スレッドから、fc->mutex を保持して呼ぶ。
 */
static void refresh_reply(const potr_context *ctx, struct potr_internal_flow_control *fc)
{
    int i;

    if (ctx->is_multi_peer || is_tcp_type(ctx->service.type))
    {
        return;
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        if (type_uses_mutual_ping(ctx->service.type))
        {
            fc->reply[i] = ctx->dest_addr[i];
            continue;
        }

        /* 片方向の受信者は、NACK・受信報告と同じ返送先を使う。 */
        endpoint_clear(&fc->reply[i]);
        fc->reply[i].address = ctx->src_addr_resolved[i];
        if (fc->reply[i].address == 0U)
        {
            fc->reply[i].address = ctx->peer_address[i];
        }

        if (ctx->service.src_port != 0U)
        {
            fc->reply[i].port = cplat_hton16(ctx->service.src_port);
        }
        else
        {
            fc->reply[i].port = ctx->peer_port[i];
        }

        if (fc->reply[i].address == 0U || fc->reply[i].port == 0U)
        {
            endpoint_clear(&fc->reply[i]);
        }
    }
}

/*
 * フロー制御パケット (状態、送出上限、理由) を相手へ送出する。fc->mutex を保持して呼ぶ。
 * N:1 モードでは、呼び出し元が peers_mutex も保持していること。
 * いずれかの経路へ送出できた場合は 1、どの経路へも送出できなかった場合は 0 を返す。
 * 送出の失敗は呼び出し元が記録だけに使う。要求は再送周期ごとに再送し、送出上限は次の契機で送出し直し、
 * 解除は送信側の要求の有効期限で補うためである。
 */
static int send_state(potr_context *ctx, struct potr_internal_flow_control *fc, const flow_account *account,
                      potr_flow_control_state state, uint32_t send_limit, uint8_t reasons)
{
    potr_packet packet;
    potr_internal_packet_session_hdr shdr = {0};
    uint8_t payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE];
    uint8_t wire[FLOW_CONTROL_WIRE_SIZE];
    potr_internal_tx_session *session = &ctx->tx_session;
    const cplat_ipv4_endpoint *dest = fc->reply;
    uint32_t received_next = 0U;
    uint32_t received_first = 0U;
    int sent_any = 0;
    int i;

    /* 再送を行う UDP では、送信側が届いたことを確かめられるよう、受け取った番号を載せる。 */
    if (is_reliable_udp_type(ctx->service.type) && (reasons & POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT) == 0U)
    {
        received_next = account->received_next;
        received_first = account->received_first;

        if (account->is_skipped != 0)
        {
            reasons = (uint8_t)(reasons | POTR_FLOW_CONTROL_REASON_SKIPPED);
        }

        /* 占有量は容量を設定した場合だけ数える。容量のない受信側は、処理の遅れで相手を止めないため、印も付けない。 */
        if (account->occupancy != 0U)
        {
            reasons = (uint8_t)(reasons | POTR_FLOW_CONTROL_REASON_PENDING);
        }
    }

    shdr.service_id = ctx->service.service_id;
    shdr.session_id = ctx->session_id;
    session_ts_to_hdr(&ctx->session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);

    if (ctx->is_multi_peer)
    {
        potr_internal_peer_context *peer = potr_internal_peer_find_by_id(ctx, account->peer_id);

        /* 切断して解放済みのピアには、宛先と鍵が残っていないため送出しない。 */
        if (peer == NULL)
        {
            return 0;
        }

        shdr.session_id = peer->session_id;
        session_ts_to_hdr(&peer->session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);
        session = &peer->tx_session;
        dest = peer->dest_addr;
    }

    if (potr_internal_packet_build_flow_control(&packet, &shdr, payload, state, send_limit, reasons, received_next,
                                                received_first) != POTR_OK)
    {
        return 0;
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        size_t wire_size = sizeof(wire);

        if (is_tcp_type(ctx->service.type))
        {
            if (ctx->tcp_conn_fd[i] == CPLAT_INVALID_SOCKET)
            {
                continue;
            }

            /* 書き込めない経路は、受信スレッドが切断を検知する。送出できた経路の有無だけを記録する。 */
            cplat_local_lock_lock(ctx->tcp_send_mutex[i], cplat_timespan_infinity());

            if (potr_internal_packet_seal_for_context(ctx, session, &packet, wire, &wire_size) == POTR_OK)
            {
                int send_result = potr_internal_tcp_send_all_locked(ctx, i, wire, wire_size, NULL, NULL);

                potr_internal_trace_point_send(ctx, i, &packet, wire, wire_size, NULL, send_result, 0);

                if (send_result == POTR_OK)
                {
                    sent_any = 1;
                }
            }

            cplat_local_lock_unlock(ctx->tcp_send_mutex[i]);
            continue;
        }

        if (ctx->sock[i] == CPLAT_INVALID_SOCKET || endpoint_is_unset(&dest[i]))
        {
            continue;
        }

        /* 証明書方式でハンドシェイクが完了していない経路は、封緘に失敗するため送出しない。 */
        if (potr_internal_packet_seal_for_context(ctx, session, &packet, wire, &wire_size) == POTR_OK)
        {
            int send_result = potr_internal_udp_sendto(ctx, i, wire, wire_size, &dest[i], NULL);

            potr_internal_trace_point_send(ctx, i, &packet, wire, wire_size, &dest[i], send_result, 0);

            if (send_result == POTR_OK)
            {
                sent_any = 1;
            }
        }
    }

    return sent_any;
}

/*
 * 相手が送る 1 パケットのペイロードの最大長 [byte] を返す。相手は、相手の「自局の上限」と、この局が知らせた
 * 「自局の上限」の小さいほうで送る。相手の値が分からない間は、自局の上限を返す。
 * N:1 モードでは、呼び出し元が peers_mutex を保持する。
 */
static uint64_t received_packet_payload(const potr_context *ctx, potr_peer_id peer_id)
{
    const potr_internal_peer_context *peer;

    if (!ctx->is_multi_peer)
    {
        return (uint64_t)potr_internal_send_payload_limit(ctx, NULL);
    }

    peer = potr_internal_peer_find_by_id(ctx, peer_id);
    if (peer == NULL)
    {
        return (uint64_t)potr_internal_payload_limit(ctx);
    }

    return (uint64_t)potr_internal_send_payload_limit(ctx, peer);
}

/*
 * 1 つの受信バッファーに届くパケットの、ペイロードの最大長 [byte] を返す。
 * N:1 モードでは、すべてのピアが 1 つのソケットを共有するため、接続中のピアの最大値とする。
 * 小さいほうに合わせると、大きいパケットを送るピアの分で受信バッファーがあふれる。
 * 接続中のピアがない場合は、自局の上限を返す。N:1 モードでは、呼び出し元が peers_mutex を保持する。
 */
static uint64_t largest_packet_payload(const potr_context *ctx)
{
    uint64_t largest = 0U;
    int i;

    if (!ctx->is_multi_peer)
    {
        return (uint64_t)potr_internal_send_payload_limit(ctx, NULL);
    }

    for (i = 0; ctx->peers != NULL && i < ctx->max_peers; i++)
    {
        if (ctx->peers[i].active)
        {
            uint64_t payload = (uint64_t)potr_internal_send_payload_limit(ctx, &ctx->peers[i]);

            if (payload > largest)
            {
                largest = payload;
            }
        }
    }

    if (largest == 0U)
    {
        largest = (uint64_t)potr_internal_payload_limit(ctx);
    }

    return largest;
}

/*
 * 届くパケットの大きさが変わった場合に、受信バッファーの幅を求め直す。
 * すでに知らせた送出上限は変えない。求め直した幅は、次に知らせる送出上限から使う。
 * fc->mutex を保持して呼ぶ (N:1 モードでは peers_mutex も)。サービスを開く処理からは、ロックなしで呼ぶ。
 */
static void update_buffer_width(potr_context *ctx, struct potr_internal_flow_control *fc)
{
    uint64_t payload;

    if (fc->receive_buffer_used == 0)
    {
        return;
    }

    payload = largest_packet_payload(ctx);
    if (payload == fc->receive_buffer_payload)
    {
        return;
    }

    fc->receive_buffer_payload = payload;
    fc->receive_buffer_width = flow_receive_buffer_width(
        fc->receive_buffer_size, ctx->flow_control_config.receive_buffer_percent, (uint32_t)payload);

    /* 幅は SO_RCVBUF (int) を 1 パケットの見積もり (2,000 byte 以上) で割った値以下のため、uint32_t に収まる。 */
    ctx->flow_receive_buffer_width = (uint32_t)total_buffer_width(fc);
    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
               "flow_control[service_id=%" PRId64 "]: OS receive buffer=%" PRIu64 " payload=%" PRIu64 " width=%" PRIu64
               " packets",
               ctx->service.service_id, fc->receive_buffer_size, payload, fc->receive_buffer_width);
}

/*
 * OS の受信バッファーに基づく全体の幅を返す。
 * 下限 (POTR_FLOW_RECEIVE_BUFFER_WIDTH_MIN) は全体の幅に適用し、N:1 モードのピアごとの幅には適用しない。
 * これにより、順番の許可で同時に許可を持てるピア数 (全体の幅 ÷ POTR_FLOW_TURN_WIDTH) が常に 1 以上になる。
 */
static uint64_t total_buffer_width(const struct potr_internal_flow_control *fc)
{
    uint64_t width = fc->receive_buffer_width;

    if (width < (uint64_t)POTR_FLOW_RECEIVE_BUFFER_WIDTH_MIN)
    {
        width = (uint64_t)POTR_FLOW_RECEIVE_BUFFER_WIDTH_MIN;
    }

    return width;
}

/*
 * N:1 モードでのピアごとの幅 (全体の幅 ÷ 送信中のピア数、切り捨て) を返す。
 * 送信中のピアがない場合は 1 として計算する。下限は適用しない。fc->mutex を保持して呼ぶ。
 */
static uint64_t multi_peer_width(const struct potr_internal_flow_control *fc)
{
    uint64_t divisor = 1U;

    if (fc->active_sender_count > 0U)
    {
        divisor = (uint64_t)fc->active_sender_count;
    }

    return total_buffer_width(fc) / divisor;
}

/* N:1 モードで順番の許可 (ピアごとの幅が POTR_FLOW_TURN_WIDTH 未満) が有効かを返す。fc->mutex を保持して呼ぶ。 */
static int is_turn_mode(const potr_context *ctx, const struct potr_internal_flow_control *fc)
{
    if (!ctx->is_multi_peer || fc->receive_buffer_used == 0)
    {
        return 0;
    }

    return multi_peer_width(fc) < (uint64_t)POTR_FLOW_TURN_WIDTH;
}

/* 相手へ知らせた送出上限が、次に受信する通番より先にある (許可を持つ) かを返す。fc->mutex を保持して呼ぶ。 */
static int account_has_grant(const flow_account *account)
{
    return account->notified != 0 && account->has_next_seq != 0 &&
           (int32_t)(account->notified_limit - account->next_seq) > 0;
}

/* 相手が保持している許可の残りパケット数 (送出上限 − 次に受信する通番) を返す。許可を持たない場合は 0。 */
static uint32_t account_remaining_grant(const flow_account *account)
{
    if (!account_has_grant(account))
    {
        return 0U;
    }

    return account->notified_limit - account->next_seq;
}

/*
 * 順番の許可で、ピアの未使用の許可が有効期限を過ぎて送信側で縮められたとみなせるかを返す。
 * 最後の DATA 受理と、送出上限を進める通知の送出成功の、新しいほうから有効期限を数える。
 * 時刻を取得できなかった場合 (has_now == 0) は安全側として期限切れとみなさない。
 * fc->mutex を保持して呼ぶ。
 */
static int account_grant_expired(const potr_context *ctx, const flow_account *account, cplat_monotonic_time now,
                                 int has_now)
{
    cplat_monotonic_time since;
    cplat_monotonic_time deadline;
    int order = 0;

    if (has_now == 0 || !potr_internal_optional_monotonic_time_is_set(&account->last_limit_advance_at) ||
        cplat_timespan_is_zero(ctx->flow_control_config.request_lifetime))
    {
        return 0;
    }

    since = account->last_limit_advance_at.value;
    if (potr_internal_optional_monotonic_time_is_set(&account->last_data_at) &&
        cplat_monotonic_time_compare(&account->last_data_at.value, &since, &order) == CPLAT_OK && order > 0)
    {
        since = account->last_data_at.value;
    }

    return cplat_monotonic_time_add_timespan(&since, &ctx->flow_control_config.request_lifetime, &deadline) ==
               CPLAT_OK &&
           cplat_monotonic_time_compare(&now, &deadline, &order) == CPLAT_OK && order >= 0;
}

/* 順番の許可で合計と補充の計算に使う未使用の許可数を返す。期限切れの許可は 0 とする。fc->mutex を保持して呼ぶ。 */
static uint32_t account_effective_remaining_grant(const potr_context *ctx, const flow_account *account,
                                                  cplat_monotonic_time now, int has_now)
{
    uint32_t remaining = 0U;

    if (account_grant_expired(ctx, account, now, has_now) == 0)
    {
        remaining = account_remaining_grant(account);
    }

    /* 送出準備と送出完了の間に別の問い合わせが来ても、予約した許可は重ねて配らない。 */
    if (account->reserved != 0 && (int32_t)(account->reserved_limit - account->next_seq) > 0)
    {
        uint32_t reserved = account->reserved_limit - account->next_seq;

        if (reserved > remaining)
        {
            remaining = reserved;
        }
    }

    return remaining;
}

/*
 * 占有量による許可数を返す。容量が 0 の受信側では UINT32_MAX を返す。
 * 占有量が要求のしきい値を超えている場合は 0、それ以外は
 * (要求のしきい値 − 占有量) ÷ 1 パケットの大きさ (切り捨て) + 1 とする。
 * 1 パケットの大きさは、相手が送る 1 パケットのペイロードの最大長と「そのセッションで受信した DATA パケット 1 個の
 * 展開後の大きさの最大値」の大きいほうとする。fc->mutex を保持して呼ぶ。
 */
static uint32_t occupancy_allowance(const struct potr_internal_flow_control *fc, const flow_account *account)
{
    uint64_t packet_size;

    if (fc->capacity == 0U)
    {
        return UINT32_MAX;
    }

    if (account->occupancy > fc->suppress_size)
    {
        return 0U;
    }

    packet_size = account->packet_payload;

    if (account->max_packet_size > packet_size)
    {
        packet_size = account->max_packet_size;
    }

    /* 要求のしきい値は容量 (uint32_t) 以下、packet_size は 1 以上のため、商は uint32_t に収まる。 */
    return (uint32_t)((fc->suppress_size - account->occupancy) / packet_size) + 1U;
}

/*
 * 受信バッファーの幅による許可数を返す。
 * N:1 モード以外では全体の幅 (下限 POTR_FLOW_RECEIVE_BUFFER_WIDTH_MIN 以上) を返す。
 * N:1 モードでは全体の幅を送信中のピア数で割ったピアごとの幅を使う。
 * ピアごとの幅が POTR_FLOW_TURN_WIDTH 未満 (順番の許可) の場合は、許可を持つピアには残りパケット数、
 * それ以外のピア (待っているピアと送信中でないピア) には 0 を返す。
 * ピアごとの幅が POTR_FLOW_TURN_WIDTH 以上 (通常の配分) の場合は、すでに知らせた送出上限を戻さないよう、
 * ピアごとの幅と受けた許可の残りの大きいほうを返す。
 * fc->mutex を保持して呼ぶ (N:1 モードでは peers_mutex も)。
 */
static uint32_t buffer_allowance(const potr_context *ctx, const struct potr_internal_flow_control *fc,
                                 const flow_account *account)
{
    uint64_t width;
    uint32_t remaining;

    if (!ctx->is_multi_peer)
    {
        /* 幅は SO_RCVBUF (int) を 1 パケットの見積もり (2,000 byte 以上) で割った値以下のため、uint32_t に収まる。 */
        return (uint32_t)total_buffer_width(fc);
    }

    remaining = account_remaining_grant(account);
    width = multi_peer_width(fc);

    if (width < (uint64_t)POTR_FLOW_TURN_WIDTH)
    {
        return remaining;
    }

    if (width < (uint64_t)remaining)
    {
        return remaining;
    }

    return (uint32_t)width;
}

/*
 * window_size による許可数を返す。相手は、控えに残っていない DATA を再送できない。自局は、受信ウィンドウに収まらない DATA を
 * 保持できない。このため、両端の window_size の小さいほうより 1 つ少ない数とする。
 * 相手の window_size が分かるまでは、相手の控えの数に関係なく再送できる 1 とする。fc->mutex を保持して呼ぶ。
 */
static uint32_t window_allowance(const struct potr_internal_flow_control *fc, const flow_account *account)
{
    uint32_t window_size = fc->window_size;

    if (window_size == 0U)
    {
        return UINT32_MAX;
    }

    if (account->peer_window_size == 0U)
    {
        return 1U;
    }

    if (account->peer_window_size < window_size)
    {
        window_size = account->peer_window_size;
    }

    return flow_window_width(window_size);
}

/*
 * 許可数を返す。占有量による許可数、受信バッファーの幅による許可数、window_size による許可数の最小値とする。
 * 容量が 0 の受信側では占有量による許可数を使わない。TCP では window_size による許可数を使わない。
 * OS の受信バッファーに基づく送出上限を使わない受信側では、受信バッファーの幅による許可数を使わない。
 * 資源は、どちらかを使う受信側にだけ生成する。fc->mutex を保持して呼ぶ (N:1 モードでは peers_mutex も)。
 */
static uint32_t send_allowance(const potr_context *ctx, const struct potr_internal_flow_control *fc,
                               const flow_account *account)
{
    const uint32_t by_window = window_allowance(fc, account);
    uint32_t allowance = occupancy_allowance(fc, account);

    if (by_window < allowance)
    {
        allowance = by_window;
    }

    if (fc->receive_buffer_used != 0)
    {
        uint32_t width = buffer_allowance(ctx, fc, account);

        if (width < allowance)
        {
            allowance = width;
        }
    }

    return allowance;
}

/*
 * 送出上限を知らせた記録を更新する。許可数が 1 以上 (send_limit > next_seq) の場合は、
 * 順番の許可の公平性判定に使う許可順序番号 (last_grant_seq) も更新する。
 * multicast と broadcast の受信者で、採用した後の最初の更新をまだ送出していない場合は、更新の位置を乱数で決める。
 * 受信者の全員が同じ番号で更新を送ると、送信者へ通知が集中するためである。fc->mutex を保持して呼ぶ。
 */
static void record_notified(const potr_context *ctx, struct potr_internal_flow_control *fc, flow_account *account,
                            uint32_t send_limit)
{
    int advanced = account->notified == 0 || (int32_t)(send_limit - account->notified_limit) > 0;
    cplat_monotonic_time now = {0, 0};
    int has_now = 0;

    account->notified = 1;
    account->notified_base = account->next_seq;
    account->notified_limit = send_limit;

    if (advanced != 0 || account->first_update_pending != 0)
    {
        has_now = cplat_monotonic_time_now(&now) == CPLAT_OK;
    }

    if (account->first_update_pending != 0)
    {
        const uint32_t half = (send_limit - account->next_seq) / 2U;

        account->first_update_position = 1U + potr_internal_spread_value(now, ctx->session_id, half != 0U ? half : 1U);
    }

    if (advanced != 0)
    {
        /* 時計を取得できない場合は、時刻未記録として期限切れにしません。 */
        if (has_now != 0)
        {
            potr_internal_optional_monotonic_time_set(&account->last_limit_advance_at, now);
        }
        else
        {
            potr_internal_optional_monotonic_time_clear(&account->last_limit_advance_at);
        }
    }

    if (advanced != 0 && (int32_t)(send_limit - account->next_seq) > 0)
    {
        fc->grant_seq_counter++;
        account->last_grant_seq = fc->grant_seq_counter;
    }
}

/* 現在の状態の値を返す。要求中なら抑制の要求、それ以外は解除とする。fc->mutex を保持して呼ぶ。 */
static potr_flow_control_state current_state(const struct potr_internal_flow_control *fc, const flow_account *account)
{
    if (is_requesting(fc, account))
    {
        return POTR_FLOW_CONTROL_STATE_SUPPRESS;
    }

    return POTR_FLOW_CONTROL_STATE_RESUME;
}

/*
 * 送信中のピアとして記録する。直近の要求再送間隔内に DATA または問い合わせを受けた時刻を更新し、
 * 送信中でなかった場合は active_sender_count を 1 増やして 1 を返す。すでに送信中だった場合は 0 を返す。
 * fc->mutex を保持して呼ぶ。
 */
static int mark_sending_active(struct potr_internal_flow_control *fc, flow_account *account, cplat_monotonic_time now)
{
    potr_internal_optional_monotonic_time_set(&account->last_active_at, now);

    if (account->sending_active == 0)
    {
        account->sending_active = 1;
        fc->active_sender_count++;
        return 1;
    }

    return 0;
}

/*
 * 順番の許可で 1 回に割り当てる許可数を返す。
 * POTR_FLOW_TURN_WIDTH (4)、占有量による許可数、window_size による許可数の最小値とする。
 * fc->mutex を保持して呼ぶ。
 */
static uint32_t turn_grant_allowance(const struct potr_internal_flow_control *fc, const flow_account *account)
{
    uint32_t grant = (uint32_t)POTR_FLOW_TURN_WIDTH;
    uint32_t occ = occupancy_allowance(fc, account);
    uint32_t by_window = window_allowance(fc, account);

    if (occ < grant)
    {
        grant = occ;
    }

    if (by_window < grant)
    {
        grant = by_window;
    }

    return grant;
}

/*
 * 順番の許可では、活動の有無によらず、全ピアの未使用の許可の合計で全体の幅を守る。
 * 最後の DATA 受理と、送出上限を進める通知の送出成功の、新しいほうから有効期限以上経過した許可は数えない。
 * 待機中または半分以上使ったピアへ、最後の許可から最も長く待った順に補充する。
 * 1 回の許可は POTR_FLOW_TURN_WIDTH までで、残りの枠が少なければその分だけ出す。
 * 通常配分からの切り替え直後に旧許可が幅を超えている間は、新しい許可を出さない。
 * target_peer_id に許可を送出できた場合は 1、それ以外は 0 を返す。
 * fc->mutex と peers_mutex を保持して呼ぶ。
 */
static int dispatch_turn_grants(potr_context *ctx, struct potr_internal_flow_control *fc, potr_peer_id target_peer_id,
                                cplat_monotonic_time now, int has_now)
{
    uint64_t width;
    uint64_t used = 0U;
    flow_account *account;
    int granted_target = 0;

    fc->turn_grant_retry = 0;

    if (!is_turn_mode(ctx, fc))
    {
        return 0;
    }

    width = total_buffer_width(fc);

    for (account = fc->accounts; account != NULL; account = account->next)
    {
        used += (uint64_t)account_effective_remaining_grant(ctx, account, now, has_now);
    }

    if (used >= width)
    {
        return 0;
    }

    fc->grant_try_epoch++;

    while (used < width)
    {
        flow_account *best = NULL;
        uint32_t grant;
        uint32_t remaining;
        uint32_t send_limit;
        int expired;

        for (account = fc->accounts; account != NULL; account = account->next)
        {
            remaining = account_effective_remaining_grant(ctx, account, now, has_now);

            if (account->sending_active == 0 || account->has_next_seq == 0 || account->refused != 0 ||
                is_requesting(fc, account) || remaining > (uint32_t)POTR_FLOW_TURN_REFILL_CANDIDATE_REMAINING ||
                account->last_try_epoch == fc->grant_try_epoch || turn_grant_allowance(fc, account) <= remaining)
            {
                continue;
            }

            if (best == NULL || account->last_grant_seq < best->last_grant_seq)
            {
                best = account;
            }
        }

        if (best == NULL)
        {
            break;
        }

        best->last_try_epoch = fc->grant_try_epoch;
        expired = account_grant_expired(ctx, best, now, has_now);
        remaining = (expired != 0) ? 0U : account_remaining_grant(best);
        grant = turn_grant_allowance(fc, best) - remaining;

        if ((uint64_t)grant > width - used)
        {
            grant = (uint32_t)(width - used);
        }

        send_limit = best->next_seq + remaining + grant;

        /* 同値以下では新しい許可を渡さず、期限も延ばさない。既存の初期の幅だけを持つピアは飛ばす。 */
        if (expired != 0 && best->notified != 0 && (int32_t)(send_limit - best->notified_limit) <= 0)
        {
            continue;
        }

        /* 許可を渡すのは要求中でないピアだけのため、状態は解除、理由はなしになる。 */
        if (send_state(ctx, fc, best, POTR_FLOW_CONTROL_STATE_RESUME, send_limit, 0U) != 0)
        {
            record_notified(ctx, fc, best, send_limit);
            best->resume_pending = 0;
            used += (uint64_t)grant;

            if (target_peer_id != POTR_PEER_NA && best->peer_id == target_peer_id)
            {
                granted_target = 1;
            }
        }
        else
        {
            fc->turn_grant_retry = 1;
        }
    }

    if (used >= width)
    {
        fc->turn_grant_retry = 0;
    }

    return granted_target;
}

/*
 * 占有量が解除のしきい値を下回っているかを返す。容量が 0 の受信側は、占有量の条件を常に満たすものとして扱う。
 * fc->mutex を保持して呼ぶ。
 */
static int below_resume(const struct potr_internal_flow_control *fc, const flow_account *account)
{
    return fc->capacity == 0U || account->occupancy < fc->resume_size;
}

/*
 * 通信記録による要求と解除に、送出上限を載せられるかを返す。
 * 送出上限を使わない受信側と、次に受信する通番がまだ分からない相手では、載せる送出上限がない。
 * fc->mutex を保持して呼ぶ。
 */
static int has_send_limit(const struct potr_internal_flow_control *fc, const flow_account *account)
{
    return !is_unlimited_mode(fc) && account->has_next_seq != 0;
}

/*
 * 状態と送出上限 (次に受信する通番 + 許可数) を送出する。fc->mutex を保持して呼ぶ (N:1 モードでは peers_mutex も)。
 * 抑制の要求には、その時点の理由を載せる。通信記録の理由は、送出上限の計算に関与しない。
 * 理由が通信記録だけで、載せる送出上限がない場合は、送出上限を運ばない要求を送出する。
 * 容量の理由がある場合は、次に受信する通番が分からなくても送出上限を載せる (容量を使う受信側は必ず送出上限を使うため)。
 * 送出できた場合は、知らせた範囲を記録する。送出できなかった場合は記録を変えず、次の契機で送出し直す。
 */
static void notify_state(potr_context *ctx, struct potr_internal_flow_control *fc, flow_account *account,
                         potr_flow_control_state state)
{
    uint8_t reasons = 0U;
    uint32_t send_limit;

    if (state == POTR_FLOW_CONTROL_STATE_SUPPRESS)
    {
        reasons = request_reasons(fc, account);

        if (flow_request_is_trace_only(reasons) && !has_send_limit(fc, account))
        {
            notify_without_limit(ctx, fc, account, state, reasons);
            return;
        }
    }

    send_limit = account->next_seq + send_allowance(ctx, fc, account);

    if (send_state(ctx, fc, account, state, send_limit, reasons) != 0)
    {
        record_notified(ctx, fc, account, send_limit);
    }
}

/*
 * 送出上限を運ばない要求または解除を送出する。送出上限の欄は 0 とし、知らせた範囲を記録しない。
 * 送出の失敗は、要求の再送と、送信側の要求の有効期限で補うため、結果は使わない。
 * fc->mutex を保持して呼ぶ (N:1 モードでは peers_mutex も)。
 */
static void notify_without_limit(potr_context *ctx, struct potr_internal_flow_control *fc, const flow_account *account,
                                 potr_flow_control_state state, uint8_t reasons)
{
    (void)send_state(ctx, fc, account, state, 0U, (uint8_t)(reasons | POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT));
}

/*
 * 相手を採用した後の最初の通知として、その時点の状態と送出上限を送出する。
 * 通信記録による要求を始めた後に採用した相手では、この送出を最初の要求とし、再送の予定を設定する。
 * fc->mutex を保持して呼ぶ (N:1 モードでは peers_mutex も)。
 */
static void notify_current(potr_context *ctx, struct potr_internal_flow_control *fc, flow_account *account)
{
    if (is_requesting(fc, account) && !potr_internal_optional_monotonic_time_is_set(&account->next_request_at))
    {
        cplat_monotonic_time now;

        /* 時刻を取得できない場合は未設定のままとし、次の周期処理で再送する。 */
        if (cplat_monotonic_time_now(&now) == CPLAT_OK)
        {
            account->next_request_at = next_request_time(ctx, potr_internal_optional_monotonic_time_some(now));
        }
    }

    notify_state(ctx, fc, account, current_state(fc, account));
}

/*
 * 送出上限を使わない受信側が、「上限なし」(送出上限の欄は 0) を 1 回送出する。
 * fc->mutex を保持して呼ぶ (N:1 モードでは peers_mutex も)。
 * 送出できた場合は知らせたことを記録し、できなかった場合は次の契機で送出し直す。
 * 「上限なし」は TCP だけが使う。通信記録による要求のためだけに資源を持つ multicast と broadcast の受信者は、何も送出しない。
 */
static void notify_unlimited(potr_context *ctx, struct potr_internal_flow_control *fc, flow_account *account)
{
    if (!is_tcp_type(ctx->service.type))
    {
        return;
    }

    if (send_state(ctx, fc, account, POTR_FLOW_CONTROL_STATE_UNLIMITED, 0U, 0U) != 0)
    {
        account->notified = 1;
        account->notified_base = account->next_seq;
        account->notified_limit = 0U;
    }
}

/*
 * 相手のセッションを記録する。セッションが変わった場合は新しい通信として、送出上限をまだ知らせていない状態に戻す。
 * fc->mutex を保持して呼ぶ。
 */
static void adopt_session(struct potr_internal_flow_control *fc, flow_account *account, uint32_t session_id,
                          const cplat_utc_time *session_ts)
{
    if (account->session_id != session_id || account->session_ts.tv_sec != session_ts->tv_sec ||
        account->session_ts.tv_nsec != session_ts->tv_nsec)
    {
        clear_sending_active(fc, account);
        account->notified = 0;
        account->has_next_seq = 0;
        potr_internal_optional_monotonic_time_clear(&account->last_data_at);
        potr_internal_optional_monotonic_time_clear(&account->last_limit_advance_at);
        account->reserved = 0;
        potr_internal_optional_monotonic_time_clear(&account->last_active_at);
        account->last_grant_seq = 0U;
        account->max_packet_size = 0U;
        account->peer_window_size = 0U;
        account->received_next = 0U;
        account->received_first = 0U;
        account->is_skipped = 0;
        account->first_update_pending = fc->one_to_many_receiver;
        account->first_update_position = 0U;

        /* 新しいセッションの相手は、通信記録による要求をまだ受けていない。次の周期処理で、待たずに要求する。 */
        if (fc->trace_requesting != 0)
        {
            potr_internal_optional_monotonic_time_clear(&account->next_request_at);
        }
    }

    account->session_id = session_id;
    account->session_ts = *session_ts;
}

/* 抑制の要求を次に再送する時刻を返す。一対多の受信者は、再送の間隔を 100% から 150% の範囲でばらつかせる。 */
static potr_internal_optional_monotonic_time next_request_time(const potr_context *ctx,
                                                               potr_internal_optional_monotonic_time now)
{
    cplat_timespan interval = ctx->flow_control_config.request_interval;
    cplat_monotonic_time next;

    if (!potr_internal_optional_monotonic_time_is_set(&now))
    {
        return potr_internal_optional_monotonic_time_none();
    }

    if (type_uses_shared_destination(ctx->service.type))
    {
        uint32_t random_value = 0U;
        int64_t interval_ns = 0;

        /* 乱数を取得できない場合は、ばらつきなしの再送周期を使う。 */
        if (cplat_random_bytes(&random_value, sizeof(random_value)) == CPLAT_OK &&
            cplat_timespan_to_nanoseconds(&interval, &interval_ns) == CPLAT_OK && interval_ns > 0)
        {
            cplat_timespan jitter = {0, (int64_t)((uint64_t)random_value % ((uint64_t)interval_ns / 2U + 1U))};
            cplat_timespan varied;

            if (cplat_timespan_add(&interval, &jitter, &varied) == CPLAT_OK)
            {
                interval = varied;
            }
        }
    }

    if (cplat_monotonic_time_add_timespan(&now.value, &interval, &next) != CPLAT_OK)
    {
        return potr_internal_optional_monotonic_time_none();
    }

    return potr_internal_optional_monotonic_time_some(next);
}

/* 容量を理由とする要求を始め、抑制の要求を送出する。fc->mutex を保持して呼ぶ (N:1 モードでは peers_mutex も)。 */
static void start_request(potr_context *ctx, struct potr_internal_flow_control *fc, flow_account *account,
                          potr_internal_optional_monotonic_time now)
{
    account->capacity_requesting = 1;
    send_request(ctx, fc, account, now);
}

/*
 * その時点の理由の組で抑制の要求を送出し、次の再送を予定する。再送の周期は、理由によらず 1 系統とする。
 * fc->mutex を保持して呼ぶ (N:1 モードでは peers_mutex も)。
 */
static void send_request(potr_context *ctx, struct potr_internal_flow_control *fc, flow_account *account,
                         potr_internal_optional_monotonic_time now)
{
    account->next_request_at = next_request_time(ctx, now);
    notify_state(ctx, fc, account, POTR_FLOW_CONTROL_STATE_SUPPRESS);
}

/*
 * 通信記録による抑制の開始と終わりを、すべての相手への要求へ反映する。変化がない場合は何もしない。
 * トレースのスレッドは、相手へ送出しない。送出が詰まると、記録の書き出しも止まるためである。
 * 受信スレッドから、fc->mutex を保持して呼ぶ (N:1 モードでは peers_mutex も)。
 */
static void sync_trace_request_locked(potr_context *ctx, struct potr_internal_flow_control *fc,
                                      cplat_monotonic_time now)
{
    int suppressing = potr_internal_trace_recorder_is_suppressing(ctx->trace_recorder);

    if (suppressing != 0 && fc->trace_requesting == 0)
    {
        request_trace_suppression(ctx, fc, now);
    }
    else if (suppressing == 0 && fc->trace_requesting != 0)
    {
        release_trace_suppression(ctx, fc, now);
    }
    else
    {
        /* 抑制の状態は変わっていない。要求の再送は、周期処理が行う。 */
    }
}

/* 通信記録を理由とする要求を始め、すべての相手へ送出する。fc->mutex を保持して呼ぶ (N:1 モードでは peers_mutex も)。 */
static void request_trace_suppression(potr_context *ctx, struct potr_internal_flow_control *fc,
                                      cplat_monotonic_time now)
{
    flow_account *account;

    fc->trace_requesting = 1;
    POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
               "flow_control[service_id=%" PRId64 "]: requested suppression because of unwritten trace records",
               ctx->service.service_id);

    if (!ctx->is_multi_peer)
    {
        if (is_requesting(fc, &fc->service))
        {
            send_request(ctx, fc, &fc->service, potr_internal_optional_monotonic_time_some(now));
        }

        return;
    }

    for (account = fc->accounts; account != NULL; account = account->next)
    {
        if (is_requesting(fc, account))
        {
            send_request(ctx, fc, account, potr_internal_optional_monotonic_time_some(now));
        }
    }
}

/*
 * 通信記録を理由とする要求を取り消す。容量の理由が残る相手へは容量だけの要求を、ほかの相手へは解除を送出する。
 * 順番の許可では、要求中のピアに許可を出していないため、解除の時点で許可を配り直す。
 * fc->mutex を保持して呼ぶ (N:1 モードでは peers_mutex も)。
 */
static void release_trace_suppression(potr_context *ctx, struct potr_internal_flow_control *fc,
                                      cplat_monotonic_time now)
{
    flow_account *account;

    POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
               "flow_control[service_id=%" PRId64 "]: resumed from suppression because of unwritten trace records",
               ctx->service.service_id);

    if (!ctx->is_multi_peer)
    {
        fc->service.resume_pending = is_requesting(fc, &fc->service);
        fc->trace_requesting = 0;

        if (is_requesting(fc, &fc->service))
        {
            send_request(ctx, fc, &fc->service, potr_internal_optional_monotonic_time_some(now));
            fc->service.resume_pending = 0;
        }

        resume_after_trace(ctx, fc, &fc->service);
        return;
    }

    for (account = fc->accounts; account != NULL; account = account->next)
    {
        account->resume_pending = is_requesting(fc, account);
    }

    fc->trace_requesting = 0;

    for (account = fc->accounts; account != NULL; account = account->next)
    {
        if (account->resume_pending != 0 && is_requesting(fc, account))
        {
            send_request(ctx, fc, account, potr_internal_optional_monotonic_time_some(now));
            account->resume_pending = 0;
        }
    }

    /* 許可を渡せたピアには、許可を載せた解除を送出済みになる。 */
    (void)dispatch_turn_grants(ctx, fc, POTR_PEER_NA, now, 1);

    for (account = fc->accounts; account != NULL; account = account->next)
    {
        resume_after_trace(ctx, fc, account);
    }
}

/*
 * 通信記録による要求を取り消した相手へ、解除をまだ送出していなければ送出する。
 * 載せる送出上限がない場合は、送出上限を運ばない解除とする。
 * fc->mutex を保持して呼ぶ (N:1 モードでは peers_mutex も)。
 */
static void resume_after_trace(potr_context *ctx, struct potr_internal_flow_control *fc, flow_account *account)
{
    if (account->resume_pending == 0)
    {
        return;
    }

    account->resume_pending = 0;

    if (has_send_limit(fc, account))
    {
        notify_state(ctx, fc, account, POTR_FLOW_CONTROL_STATE_RESUME);
    }
    else
    {
        notify_without_limit(ctx, fc, account, POTR_FLOW_CONTROL_STATE_RESUME, 0U);
    }
}

/*
 * 順序どおりに受信した DATA パケットを 1 個処理した後の判定を行う。要求なしの状態で、送出上限を知らせた後に呼ぶ。
 * fc->mutex を保持して呼ぶ。
 * 相手が送出上限まで送り終えた場合は、占有量が解除のしきい値以上なら抑制の要求へ遷移し、下回っていれば更新を送出する。
 * 相手が上限で止まっている間に、受信側が何も送出しない状態を作らないためである。
 * 送り終えていない場合は、前回知らせた範囲の半分以上を受信し、占有量が解除のしきい値を下回っていれば更新を送出する。
 * multicast と broadcast の受信者が採用した後の最初の更新だけは、半分の代わりに、乱数で決めた位置で送出する。
 * 容量が 0 の受信側は、占有量の条件を常に満たすものとして扱い、抑制の要求へ遷移しない。
 */
static void judge_progress(potr_context *ctx, struct potr_internal_flow_control *fc, flow_account *account)
{
    uint64_t received = (uint64_t)(uint32_t)(account->next_seq - account->notified_base);
    uint64_t range = (uint64_t)(uint32_t)(account->notified_limit - account->notified_base);
    int is_update_due = received * 2U >= range;

    if (account->first_update_pending != 0)
    {
        is_update_due = received >= (uint64_t)account->first_update_position;
    }

    /* 通番は循環するため、差を符号付きで見て、送出上限に達したかを判定する。 */
    if ((int32_t)(account->next_seq - account->notified_limit) >= 0)
    {
        if (!below_resume(fc, account))
        {
            cplat_monotonic_time now_value;
            potr_internal_optional_monotonic_time now = potr_internal_optional_monotonic_time_none();

            /* 時刻は要求の再送の予定にだけ使い、失敗時は未設定にして次の周期処理で再送する。 */
            if (cplat_monotonic_time_now(&now_value) == CPLAT_OK)
            {
                potr_internal_optional_monotonic_time_set(&now, now_value);
            }

            start_request(ctx, fc, account, now);
            POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                       "flow_control[service_id=%" PRId64 "]: peer=%" PRIu64 " requested suppression at send limit"
                       " (occupancy=%" PRIu64 ")",
                       ctx->service.service_id, account->peer_id, account->occupancy);
        }
        else
        {
            account->first_update_pending = 0;
            notify_state(ctx, fc, account, POTR_FLOW_CONTROL_STATE_RESUME);
        }

        return;
    }

    if (below_resume(fc, account) && is_update_due != 0)
    {
        /*
         * N:1 モードの通常の配分では、送信中のピア数が増えてピアごとの幅が小さくなった場合でも
         * すでに知らせた送出上限を戻さない。新しい送出上限が前回と同じ間は重複通知を送出しない。
         */
        if (ctx->is_multi_peer && fc->receive_buffer_used != 0)
        {
            uint32_t candidate = account->next_seq + send_allowance(ctx, fc, account);

            if ((int32_t)(candidate - account->notified_limit) <= 0)
            {
                return;
            }
        }

        account->first_update_pending = 0;
        notify_state(ctx, fc, account, POTR_FLOW_CONTROL_STATE_RESUME);
    }
}

/*
 * 送信が途切れた後に、未使用の許可を初期の幅まで縮める UDP の通信種別 (unicast、unicast_bidir、unicast_bidir_n1) かを返す。
 * multicast と broadcast では、許可を受信者ごとに持つため縮めない。
 */
static int shrinks_idle_limit(potr_type type)
{
    return type == POTR_TYPE_UNICAST || is_bidirectional_udp_type(type);
}

/*
 * 周期処理で、1 つの相手について次を行う。fc->mutex を保持して呼ぶ (N:1 モードでは peers_mutex も)。
 * - 再送周期が経過した抑制の要求を再送する。
 * - まだ知らせていない送出上限を送出し直す (証明書方式のハンドシェイクの完了待ちなどで送出できなかった場合)。
 */
static void tick_account(potr_context *ctx, struct potr_internal_flow_control *fc, flow_account *account,
                         cplat_monotonic_time now)
{
    int order = 0;

    if (is_requesting(fc, account) &&
        (!potr_internal_optional_monotonic_time_is_set(&account->next_request_at) ||
         (cplat_monotonic_time_compare(&now, &account->next_request_at.value, &order) == CPLAT_OK && order >= 0)))
    {
        send_request(ctx, fc, account, potr_internal_optional_monotonic_time_some(now));
        return;
    }

    if (account->notified == 0 && account->has_next_seq != 0 && account->refused == 0)
    {
        if (is_unlimited_mode(fc))
        {
            notify_unlimited(ctx, fc, account);
        }
        else
        {
            notify_state(ctx, fc, account, current_state(fc, account));
        }
    }
}

/*
 * 採用している相手のセッションから受けた問い合わせに対し、その時点の状態と送出上限を 1 回送出する。
 * 抑制の要求中なら抑制の要求、そうでなければ解除、送出上限を使わない受信側なら上限なし (送出上限の欄は 0) とする。
 * 採用していないセッションからの問い合わせと、multicast と broadcast で自局が載っていない問い合わせは破棄する。
 */
static void on_query(potr_context *ctx, struct potr_internal_peer_context *peer, const potr_packet *pkt)
{
    struct potr_internal_flow_control *fc = ctx->flow_control;
    flow_account *account;
    cplat_utc_time sender_ts;
    potr_peer_id peer_id;

    if (fc == NULL || potr_internal_flow_control_query_is_addressed(ctx, pkt) == 0)
    {
        return;
    }

    session_ts_from_hdr(pkt->session_tv_sec, pkt->session_tv_nsec, &sender_ts);

    if (ctx->is_multi_peer)
    {
        if (peer == NULL || peer->peer_session_known == 0 || pkt->session_id != peer->peer_session_id ||
            sender_ts.tv_sec != peer->peer_session_ts.tv_sec || sender_ts.tv_nsec != peer->peer_session_ts.tv_nsec)
        {
            return;
        }

        peer_id = peer->peer_id;
    }
    else
    {
        if (peer != NULL || ctx->peer_session_known == 0 || pkt->session_id != ctx->peer_session_id ||
            sender_ts.tv_sec != ctx->peer_session_ts.tv_sec || sender_ts.tv_nsec != ctx->peer_session_ts.tv_nsec)
        {
            return;
        }

        peer_id = POTR_PEER_NA;
    }

    cplat_local_lock_lock(fc->mutex, cplat_timespan_infinity());
    refresh_reply(ctx, fc);
    account = find_account(ctx, fc, peer_id, 1);
    if (account != NULL)
    {
        adopt_session(fc, account, pkt->session_id, &sender_ts);

        if (is_unlimited_mode(fc))
        {
            notify_unlimited(ctx, fc, account);
        }
        else if (account->has_next_seq != 0 && account->refused == 0)
        {
            int granted_self = 0;

            if (ctx->is_multi_peer && fc->receive_buffer_used != 0)
            {
                cplat_monotonic_time now = {0, 0};

                if (cplat_monotonic_time_now(&now) == CPLAT_OK)
                {
                    (void)mark_sending_active(fc, account, now);

                    if (is_turn_mode(ctx, fc))
                    {
                        granted_self = dispatch_turn_grants(ctx, fc, account->peer_id, now, 1);
                    }
                }
            }

            if (granted_self == 0)
            {
                notify_state(ctx, fc, account, current_state(fc, account));
            }
        }
    }

    cplat_local_lock_unlock(fc->mutex);
}

/*
 * unicast_bidir の相手が知らせた「受け取った番号」を反映する。届いていないデータがあれば記録する。
 * send_window_mutex と callback_mutex を重ねて取得しないよう、次に使う番号を先に読む。
 */
static void accept_receive_notice(potr_context *ctx, const potr_packet *pkt, uint8_t reasons, cplat_monotonic_time now)
{
    const uint32_t next_seq = read_next_seq(&ctx->send_window, ctx->send_window_mutex);
    const potr_internal_receive_notice notice = potr_internal_receive_notice_from_packet(pkt, reasons);
    potr_internal_undelivered_reason undelivered_reason = POTR_UNDELIVERED_REASON_PEER_GONE;
    uint32_t confirmed_seq;
    int is_undelivered;

    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
    confirmed_seq = ctx->delivery.confirmed_seq;
    is_undelivered = potr_internal_delivery_accept_single(&ctx->delivery, &notice, next_seq, now, &undelivered_reason);
    cplat_local_lock_unlock(ctx->callback_mutex);

    if (is_undelivered != 0)
    {
        potr_internal_report_undelivered(ctx, POTR_PEER_NA, undelivered_reason, confirmed_seq, next_seq);
    }
}

/* 残り時間を、確認し直すまでの待機の上限に丸める。 */
static cplat_timespan recheck_wait(cplat_monotonic_time now, potr_internal_optional_monotonic_time until)
{
    cplat_timespan remaining = {0, 0};
    cplat_timespan cap = {0, (int64_t)POTR_INTERNAL_FLOW_RECHECK_MS * INT64_C(1000000)};
    int order = 0;
    if (potr_internal_optional_monotonic_time_is_set(&until) &&
        cplat_monotonic_time_compare(&until.value, &now, &order) == CPLAT_OK && order > 0 &&
        cplat_monotonic_time_difference(&until.value, &now, &remaining) == CPLAT_OK &&
        cplat_timespan_compare(&remaining, &cap, &order) == CPLAT_OK && order < 0)
    {
        return remaining;
    }

    return cap;
}

/*
 * 送出上限を運ばない印が立っている抑制の要求または解除かを返す。形式が不正なパケットは 0 とする。
 * on_packet() が破棄するパケットで、送出上限の状態を変えないためである。
 */
static int is_request_without_limit(const potr_packet *pkt)
{
    potr_flow_control_state state;
    uint32_t send_limit = 0U;
    uint8_t reasons = 0U;

    return flow_control_payload_decode(pkt, &state, &send_limit, &reasons) == POTR_OK &&
           (reasons & POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT) != 0U;
}

/*
 * 次に割り当てる DATA の通番を読む。send_window は送信スレッドと接続スレッド (TCP の全経路の切断時の初期化) が
 * 更新するため、window_mutex に渡された send_window_mutex の下で読む。
 */
static uint32_t read_next_seq(const potr_internal_window *window, cplat_local_lock *window_mutex)
{
    uint32_t next_seq;

    cplat_local_lock_lock(window_mutex, cplat_timespan_infinity());
    next_seq = window->next_seq;
    cplat_local_lock_unlock(window_mutex);

    return next_seq;
}

/* 早い方の時刻を返す。未設定は「期限なし」として扱う。 */
static potr_internal_optional_monotonic_time earlier_monotonic_time(potr_internal_optional_monotonic_time current,
                                                                    potr_internal_optional_monotonic_time candidate)
{
    int order = 0;
    if (!potr_internal_optional_monotonic_time_is_set(&current) ||
        (potr_internal_optional_monotonic_time_is_set(&candidate) &&
         cplat_monotonic_time_compare(&candidate.value, &current.value, &order) == CPLAT_OK && order < 0))
    {
        return candidate;
    }

    return current;
}

/* 2 つの時刻のうち新しいほうを返す。 */
static cplat_monotonic_time later_monotonic_time(cplat_monotonic_time first, cplat_monotonic_time second)
{
    int order = 0;
    if (cplat_monotonic_time_compare(&second, &first, &order) == CPLAT_OK && order > 0)
    {
        return second;
    }

    return first;
}

/* 封緘した問い合わせを、全経路へ送出する。サービスを閉じる期限を過ぎた後は、残りの経路へ送らない。 */
static void send_query_packet(potr_context *ctx, potr_internal_tx_session *session, const potr_packet *packet,
                              const cplat_ipv4_endpoint *dest)
{
    uint8_t wire[FLOW_CONTROL_RECEIVER_QUERY_WIRE_SIZE];
    int i;

    for (i = 0; i < ctx->n_path && potr_internal_close_is_expired(ctx) == 0; i++)
    {
        size_t wire_size = sizeof(wire);
        int send_result;

        if (ctx->sock[i] == CPLAT_INVALID_SOCKET || endpoint_is_unset(&dest[i]))
        {
            continue;
        }

        /* 証明書方式でハンドシェイクが完了していない間は、封緘に失敗するため送出しない。 */
        if (potr_internal_packet_seal_for_context(ctx, session, packet, wire, &wire_size) != POTR_OK)
        {
            continue;
        }

        /* 問い合わせは、応答が届くまで周期を延ばして送出し直すため、戻り値は記録にだけ使う。 */
        send_result = potr_internal_udp_sendto(ctx, i, wire, wire_size, &dest[i], NULL);
        potr_internal_trace_point_send(ctx, i, packet, wire, wire_size, &dest[i], send_result, 0);
    }
}

/*
 * multicast と broadcast の送信者が、送信を止めている受信者と、手待ちか分からない受信者へ問い合わせる。
 * 1 パケットに収まらない受信者には、次の周期で問い合わせる。送信を止めている受信者は、範囲の終わりが
 * 手前のものから選ぶため、応答した受信者から順に入れ替わる。
 */
static void send_receiver_progress_query(potr_context *ctx, cplat_monotonic_time now, uint32_t next_seq)
{
    potr_internal_packet_session_hdr list[POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX];
    size_t count;

    count = potr_internal_receiver_query_list(ctx, now, next_seq, list, potr_internal_flow_control_query_capacity(ctx));
    potr_internal_flow_control_send_receiver_query(ctx, list, count);
}

/* 再送時刻を typed monotonic 時刻と timespan で進めます。 */
static int query_timer_due_typed(potr_internal_optional_monotonic_time *next_at, cplat_timespan *interval,
                                 cplat_timespan max_interval, cplat_monotonic_time now)
{
    cplat_timespan initial = {0, (int64_t)POTR_FLOW_QUERY_INITIAL_INTERVAL_MS * 1000000LL};
    cplat_timespan zero_span = {0, 0};
    cplat_timespan doubled;
    cplat_monotonic_time next;
    int compare = 0;
    int order = 0;

    if (cplat_timespan_compare(&max_interval, &zero_span, &compare) != CPLAT_OK || compare <= 0)
    {
        if (cplat_timespan_from_milliseconds(POTR_DEFAULT_FLOW_CONTROL_REQUEST_INTERVAL_MS, &max_interval) != CPLAT_OK)
        {
            return 0;
        }
    }

    if (cplat_timespan_compare(&initial, &max_interval, &compare) != CPLAT_OK)
    {
        return 0;
    }

    if (compare > 0)
    {
        initial = max_interval;
    }

    if (!potr_internal_optional_monotonic_time_is_set(next_at))
    {
        *interval = initial;
        if (cplat_monotonic_time_add_timespan(&now, interval, &next) != CPLAT_OK)
        {
            potr_internal_optional_monotonic_time_clear(next_at);
            return 0;
        }

        potr_internal_optional_monotonic_time_set(next_at, next);
        return 0;
    }

    if (cplat_monotonic_time_compare(&now, &next_at->value, &order) != CPLAT_OK || order < 0)
    {
        return 0;
    }

    if (cplat_timespan_add(interval, interval, &doubled) != CPLAT_OK)
    {
        doubled = max_interval;
    }

    if (cplat_timespan_compare(&doubled, &max_interval, &compare) != CPLAT_OK || compare > 0)
    {
        doubled = max_interval;
    }

    *interval = doubled;
    if (cplat_monotonic_time_add_timespan(&now, interval, &next) != CPLAT_OK)
    {
        potr_internal_optional_monotonic_time_clear(next_at);
    }
    else
    {
        potr_internal_optional_monotonic_time_set(next_at, next);
    }

    return 1;
}

/* 停止中の問い合わせを進め、次に問い合わせる単調増加時刻を返す。 */
static potr_internal_optional_monotonic_time advance_query_timer(potr_context *ctx,
                                                                 struct potr_internal_peer_context *peer,
                                                                 cplat_monotonic_time now, uint32_t next_seq)
{
    potr_internal_optional_monotonic_time *next_at = &ctx->flow_query_next_at;
    cplat_timespan *interval = &ctx->flow_query_interval;

    if (peer != NULL)
    {
        next_at = &peer->flow_query_next_at;
        interval = &peer->flow_query_interval;
    }

    if (query_timer_due_typed(next_at, interval, ctx->flow_control_config.request_interval, now))
    {
        if (type_uses_shared_destination(ctx->service.type))
        {
            send_receiver_progress_query(ctx, now, next_seq);
        }
        else
        {
            potr_internal_flow_control_send_query(ctx, peer);
        }
    }

    return *next_at;
}

/*
 * 「相手なし」への書き換え後に受信時刻を再確認する。flow_limit_mutex を保持して呼ぶ。
 * 非通知パケットの時刻更新はこのロックを取らないため、古い時刻で遷移した場合は元の値へ戻す。
 * 受信側が先に「相手なし」を見た場合も、復帰側は同じロックの下で比較交換して状態を再確認する。
 */
static int finish_limit_expiry(potr_context *ctx, uint64_t send_limit, cplat_monotonic_time received_at,
                               cplat_monotonic_time last_packet_at)
{
    cplat_monotonic_time current_last_packet = {0, 0};
    cplat_monotonic_time current_received = {0, 0};

    if (potr_internal_monotonic_atomic_time_load(&ctx->flow_last_packet_at, &current_last_packet) != CPLAT_OK ||
        potr_internal_monotonic_atomic_time_load(&ctx->flow_limit_received_at, &current_received) != CPLAT_OK ||
        current_last_packet.tv_sec != last_packet_at.tv_sec || current_last_packet.tv_nsec != last_packet_at.tv_nsec ||
        current_received.tv_sec != received_at.tv_sec || current_received.tv_nsec != received_at.tv_nsec)
    {
        uint64_t expected = POTR_FLOW_SEND_LIMIT_NO_PEER;

        /* 新しいセッションの未通知や通知済みの上限は、古い値で上書きしない。 */
        (void)cplat_atomic_compare_exchange_u64(&ctx->flow_send_limit, &expected, send_limit,
                                                CPLAT_MEMORY_ORDER_SEQ_CST);
        return 0;
    }

    return 1;
}

/*
 * 通知の受理と期限切れ遷移を flow_limit_mutex で直列化する。
 * ロックを待つ間の通知は時刻の読み直しで検出し、変化があれば制限を外さない。
 * このロックの内側では、ほかのロックを取得しない (ロック順序の末端)。
 */
static int expire_limit_if_unchanged(potr_context *ctx, uint64_t send_limit, cplat_monotonic_time received_at,
                                     cplat_monotonic_time last_packet_at)
{
    uint64_t expected = send_limit;
    int expired = 0;

    cplat_local_lock_lock(ctx->flow_limit_mutex, cplat_timespan_infinity());
    cplat_monotonic_time current_received = {0, 0};
    cplat_monotonic_time current_last_packet = {0, 0};

    if (potr_internal_monotonic_atomic_time_load(&ctx->flow_limit_received_at, &current_received) != CPLAT_OK ||
        potr_internal_monotonic_atomic_time_load(&ctx->flow_last_packet_at, &current_last_packet) != CPLAT_OK ||
        current_received.tv_sec != received_at.tv_sec || current_received.tv_nsec != received_at.tv_nsec ||
        current_last_packet.tv_sec != last_packet_at.tv_sec || current_last_packet.tv_nsec != last_packet_at.tv_nsec)
    {
        cplat_local_lock_unlock(ctx->flow_limit_mutex);
        return 0;
    }

    expired = cplat_atomic_compare_exchange_u64(&ctx->flow_send_limit, &expected, POTR_FLOW_SEND_LIMIT_NO_PEER,
                                                CPLAT_MEMORY_ORDER_SEQ_CST);
    if (expired != 0)
    {
        expired = finish_limit_expiry(ctx, send_limit, received_at, last_packet_at);
    }

    cplat_local_lock_unlock(ctx->flow_limit_mutex);

    return expired;
}

/*
 * 期限が経過した抑制の要求を、要求なし (期限は未設定、理由は 0) へ戻す (双方向 UDP の 1:1 と TCP)。
 * 呼び出し元が期限を読んだ後に、受信スレッドが要求を受けていた場合は戻さない。
 * 読み直した期限を expire_at_out に格納し、有効な要求が残っている場合は 1、残っていない場合は 0 を返す。
 */
static int refresh_request(potr_context *ctx, cplat_monotonic_time now,
                           potr_internal_optional_monotonic_time *expire_at_out)
{
    int order = 0;
    int valid = 0;

    cplat_local_lock_lock(ctx->flow_limit_mutex, cplat_timespan_infinity());
    (void)potr_internal_atomic_optional_monotonic_time_load(&ctx->flow_request_expire_at, expire_at_out);

    if (potr_internal_optional_monotonic_time_is_set(expire_at_out))
    {
        valid = cplat_monotonic_time_compare(&expire_at_out->value, &now, &order) == CPLAT_OK && order > 0;

        if (valid == 0)
        {
            potr_internal_optional_monotonic_time_clear(expire_at_out);
            potr_internal_flow_control_request_set_locked(ctx, *expire_at_out, 0U);
        }
    }

    cplat_local_lock_unlock(ctx->flow_limit_mutex);

    return valid;
}

/*
 * N:1 モードのピア 1 件について、「止める状態」(有効な抑制の要求がある、または送出上限に達している) かを判定する。
 * 呼び出し元が peers_mutex を保持していること。
 * allow_query が非 0 の場合 (送信要求や送信スレッドからの呼び出し) は、送出上限に達している間に問い合わせを進める。
 * 周期処理の積算判定など、送出する DATA がないピアを含めて判定する場合は allow_query を 0 とする。
 * allowance_out が NULL でない場合は、送出上限に達するまでに送出できる DATA のパケット数を格納する
 * (送出上限を保持していない場合と、止める状態の場合は UINT32_MAX)。
 */
static int peer_state_locked(potr_context *ctx, potr_internal_peer_context *peer, cplat_monotonic_time now,
                             int allow_query, uint32_t *allowance_out)
{
    cplat_monotonic_time limit_until = {0, 0};
    uint32_t allowance = 0U;
    uint32_t next_seq = read_next_seq(&peer->send_window, peer->send_window_mutex);
    const uint32_t initial_width = flow_initial_width(ctx->service.type, (uint32_t)ctx->global.window_size);
    potr_internal_optional_monotonic_time activity_at = potr_internal_optional_monotonic_time_some(
        later_monotonic_time(peer->flow_limit_received_at, peer->flow_last_packet_at));
    potr_internal_optional_monotonic_time idle_since = peer->flow_last_data_send_at;
    potr_internal_send_limit_state limit_state;
    int suppressed = 0;

    /* DATA 未送出では最初の上限の受理を起点とし、後続通知では延長しません。 */
    if (!potr_internal_optional_monotonic_time_is_set(&idle_since))
    {
        idle_since = peer->flow_first_limit_at;
    }

    cplat_monotonic_time idle_deadline = {0, 0};
    int order = 0;
    if (potr_internal_optional_monotonic_time_is_set(&idle_since) &&
        cplat_monotonic_time_add_timespan(&idle_since.value, &ctx->flow_control_config.request_lifetime,
                                          &idle_deadline) == CPLAT_OK &&
        cplat_monotonic_time_compare(&now, &idle_deadline, &order) == CPLAT_OK && order >= 0)
    {
        peer->flow_send_limit = flow_send_limit_clamp_initial(peer->flow_send_limit, next_seq, initial_width);
    }

    if ((peer->flow_send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK) == POTR_FLOW_SEND_LIMIT_UNNOTIFIED)
    {
        potr_internal_optional_monotonic_time_clear(&activity_at);
    }

    limit_state =
        flow_send_limit_judge(peer->flow_send_limit, initial_width, activity_at, &peer->flow_limit_stalled_at, next_seq,
                              now, ctx->flow_control_config.request_lifetime, &limit_until, &allowance);

    /* 有効期限の間、相手から何も届かなかった場合は「相手なし」へ遷移する。 */
    if (limit_state == POTR_SEND_LIMIT_EXPIRED)
    {
        peer->flow_send_limit = POTR_FLOW_SEND_LIMIT_NO_PEER;
        potr_internal_optional_monotonic_time_clear(&peer->flow_limit_stalled_at);
        potr_internal_optional_monotonic_time_clear(&peer->flow_query_next_at);
        peer->flow_query_interval = cplat_timespan_zero();
    }
    else if (limit_state != POTR_SEND_LIMIT_REACHED)
    {
        potr_internal_optional_monotonic_time_clear(&peer->flow_query_next_at);
        peer->flow_query_interval = cplat_timespan_zero();
    }

    /*
     * 期限が経過した抑制の要求は、要求なし (期限は未設定、理由は 0) へ戻す。判定は期限との比較だけで行うため結果は変わらず、
     * 要求と送出上限をどちらも持たないピアを、ピアの数 (flow_tracked_peers) から外せるようにするためである。
     */
    if (potr_internal_optional_monotonic_time_is_set(&peer->flow_request_expire_at) &&
        cplat_monotonic_time_compare(&peer->flow_request_expire_at.value, &now, &order) == CPLAT_OK && order <= 0)
    {
        potr_internal_flow_control_peer_request_set(peer, potr_internal_optional_monotonic_time_none(), 0U);
    }

    if (potr_internal_optional_monotonic_time_is_set(&peer->flow_request_expire_at) ||
        limit_state == POTR_SEND_LIMIT_REACHED)
    {
        /* 相手を切断と判定した場合は、その相手の要求と送出上限を取り消す。 */
        if (cplat_atomic_load_i32(&peer->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
        {
            potr_internal_flow_control_peer_request_set(peer, potr_internal_optional_monotonic_time_none(), 0U);
            peer->flow_send_limit = POTR_FLOW_SEND_LIMIT_NO_PEER;
            potr_internal_optional_monotonic_time_clear(&peer->flow_limit_stalled_at);
            potr_internal_optional_monotonic_time_clear(&peer->flow_query_next_at);
            peer->flow_query_interval = cplat_timespan_zero();
        }
        else
        {
            suppressed = 1;

            if (allow_query != 0 && limit_state == POTR_SEND_LIMIT_REACHED)
            {
                /* 次の問い合わせ時刻の戻り値は、N:1 の送信スレッドと送信 API が短い間隔で再確認するため使わない。 */
                (void)advance_query_timer(ctx, peer, now, next_seq);
            }
        }
    }

    potr_internal_flow_control_peer_sync(ctx, peer);

    if (allowance_out != NULL)
    {
        *allowance_out = (suppressed != 0) ? UINT32_MAX : allowance;
    }

    return suppressed;
}

/* ピアの現在の状態を、積算の判定で使う区分へ分ける。peers_mutex を保持して呼ぶ。 */
static potr_internal_flow_stall_kind peer_stall_locked(potr_context *ctx, potr_internal_peer_context *peer,
                                                       cplat_monotonic_time now)
{
    int stopping = peer_state_locked(ctx, peer, now, 0, NULL);

    /* 期限が経過した要求は peer_state_locked() が要求なしへ戻すため、期限が設定されていれば有効である。 */
    return flow_stall_classify(stopping, potr_internal_optional_monotonic_time_is_set(&peer->flow_request_expire_at),
                               peer->flow_request_reasons);
}

/* 遅いピアとして切断したセッションを受け入れない期間を返す。 */
static cplat_timespan slow_peer_reject_duration(const potr_context *ctx)
{
    cplat_timespan grace = ctx->flow_control_config.grace;
    int64_t grace_ns = 0;

    if (cplat_timespan_is_zero(grace))
    {
        (void)cplat_timespan_from_milliseconds((int64_t)POTR_DEFAULT_FLOW_CONTROL_GRACE_MS, &grace);
    }

    if (cplat_timespan_to_nanoseconds(&grace, &grace_ns) == CPLAT_OK &&
        grace_ns <= INT64_MAX / (int64_t)POTR_FLOW_UNEXCLUDE_GRACE_MULTIPLIER)
    {
        (void)cplat_timespan_from_nanoseconds(grace_ns * (int64_t)POTR_FLOW_UNEXCLUDE_GRACE_MULTIPLIER, &grace);
    }

    return grace;
}

/* 受け入れ拒否記録が期限切れか判定する。 */
static int slow_peer_reject_expired(const potr_internal_slow_peer_reject_entry *entry, cplat_monotonic_time now,
                                    cplat_timespan duration)
{
    cplat_timespan elapsed = {0, 0};
    int order = 0;

    return cplat_monotonic_time_difference(&now, &entry->disconnected_at, &elapsed) == CPLAT_OK &&
           cplat_timespan_compare(&elapsed, &duration, &order) == CPLAT_OK && order >= 0;
}

/* 受け入れ拒否記録の 1 エントリを消去し、有効件数を減算する。 */
static void slow_peer_reject_clear(potr_context *ctx, potr_internal_slow_peer_reject_entry *entry)
{
    memset(entry, 0, sizeof(*entry));

    if (ctx->flow_slow_rejected_count > 0U)
    {
        ctx->flow_slow_rejected_count--;
    }
}

/*
 * 占有量が 0 のときの、占有量による許可数 (容量から決まる最大の許可数) を返す。
 * 容量が 0 の受信側では UINT32_MAX を返す。
 * 1 パケットの大きさは、occupancy_allowance() と同じ値を使う。
 * fc->mutex を保持して呼ぶ。
 */
static uint32_t max_occupancy_allowance(const struct potr_internal_flow_control *fc, const flow_account *account)
{
    uint64_t packet_size;

    if (fc->capacity == 0U)
    {
        return UINT32_MAX;
    }

    packet_size = account->packet_payload;

    if (account->max_packet_size > packet_size)
    {
        packet_size = account->max_packet_size;
    }

    /* 要求のしきい値は容量 (uint32_t) 以下、packet_size は 1 以上のため、商は uint32_t に収まる。 */
    return (uint32_t)(fc->suppress_size / packet_size) + 1U;
}

/*
 * 受信報告の seq_num に載せる許可数の上限を返す。
 * 受信バッファーの幅 (OS の受信バッファーに基づく送出上限を使う場合)、
 * 容量から決まる最大の許可数 (容量を設定している場合)、window_size による許可数の最小値とする。
 * 送出上限を使う受信側では必ず 1 以上になる。
 * fc->mutex を保持して呼ぶ (片方向 UDP 受信者のみ対象)。
 */
static uint32_t report_max_allowance(const struct potr_internal_flow_control *fc, const flow_account *account)
{
    uint32_t allowance = max_occupancy_allowance(fc, account);
    uint32_t by_window = window_allowance(fc, account);

    if (by_window < allowance)
    {
        allowance = by_window;
    }

    if (fc->receive_buffer_used != 0)
    {
        uint32_t width = (uint32_t)total_buffer_width(fc);

        if (width < allowance)
        {
            allowance = width;
        }
    }

    return allowance;
}
