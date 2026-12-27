/**
 *******************************************************************************
 *  @file           receiver_report.c
 *  @brief          受信報告の期限と返送元の上限を管理します。
 *
 *******************************************************************************
 */
#include <string.h>
#include <inttypes.h>
#include <cplat/crt/stdlib.h>
#include <cplat/net/byteorder.h>
#include <cplat/clock/timespan.h>
#include <porter/potr_context.h>
#include <porter/porter_result.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/payload_limit.h>
#include <porter/protocol/receiver_report.h>
#include <porter/infra/potr_trace.h>

/**
 *  @brief          2 つの単調増加時刻を比較します。
 *  @param[in]      left        比較する単調増加時刻 (左辺)。
 *  @param[in]      right       比較する単調増加時刻 (右辺)。
 *  @param[out]     order_out   左辺が小さい場合は負、等しい場合は 0、大きい場合は正を格納する領域。
 *  @return         成功時は CPLAT_OK、失敗時は cplat のエラー コード。
 */
static int monotonic_compare(cplat_monotonic_time left, cplat_monotonic_time right, int *order_out);

/**
 *  @brief          左辺の単調増加時刻が右辺より後かを判定します。
 *  @param[in]      left    比較する単調増加時刻 (左辺)。
 *  @param[in]      right   比較する単調増加時刻 (右辺)。
 *  @return         左辺が右辺より後の場合は 1、それ以外 (比較に失敗した場合を含む) は 0。
 */
static int monotonic_is_after(cplat_monotonic_time left, cplat_monotonic_time right);

/**
 *  @brief          設定済みの左辺の単調増加時刻が右辺より後かを判定します。
 *  @param[in]      left    比較する有効状態付きの単調増加時刻 (左辺)。
 *  @param[in]      right   比較する単調増加時刻 (右辺)。
 *  @return         左辺が設定済みで右辺より後の場合は 1、それ以外 (未設定、比較に失敗した場合を含む) は 0。
 */
static int optional_monotonic_is_after(potr_internal_optional_monotonic_time left, cplat_monotonic_time right);

/**
 *  @brief          候補が現在の最早時刻より早い場合に、最早時刻を候補で更新します。
 *  @param[in]      candidate   最早時刻の候補。
 *  @param[in,out]  earliest    最早時刻。未設定の場合は候補で置き換える。
 */
static void monotonic_keep_earliest(cplat_monotonic_time candidate, potr_internal_optional_monotonic_time *earliest);

/**
 *  @brief          単調増加時刻に時間間隔を加算します。
 *  @param[in]      start           加算の起点となる単調増加時刻。
 *  @param[in]      duration        加算する時間間隔。
 *  @param[out]     deadline_out    加算結果の単調増加時刻を格納する領域。
 *  @return         成功時は CPLAT_OK、失敗時は cplat のエラー コード。
 */
static int monotonic_add(cplat_monotonic_time start, cplat_timespan duration, cplat_monotonic_time *deadline_out);

/**
 *  @brief          起点からの経過時間を、指定した時間間隔と比較します。
 *  @param[in]      now         現在の単調増加時刻。
 *  @param[in]      start       経過時間の起点となる単調増加時刻。
 *  @param[in]      duration    比較する時間間隔。
 *  @param[out]     order_out   経過時間が小さい場合は負、等しい場合は 0、大きい場合は正を格納する領域。
 *  @return         成功時は CPLAT_OK、時刻の差の計算に失敗した場合は CPLAT_ERR_INVALID_ARGUMENT、
 *                  比較に失敗した場合は cplat のエラー コード。
 */
static int monotonic_elapsed_compare(cplat_monotonic_time now, cplat_monotonic_time start, cplat_timespan duration,
                                     int *order_out);

static void deactivate_receiver(const potr_context *ctx, potr_internal_receiver *receiver, const char *reason);
static int receiver_limits_payload(const potr_context *ctx, const potr_internal_receiver *receiver,
                                   cplat_monotonic_time now);
static int is_monitoring_sender(const potr_context *ctx);
static uint32_t read_send_next_seq(const potr_context *ctx);
static int receiver_refresh_request(potr_internal_receiver *receiver, cplat_monotonic_time now);
static potr_internal_flow_stall_kind receiver_stall_kind(const potr_internal_receiver *receiver,
                                                         cplat_monotonic_time now, int limit_reached);
static int receiver_counted_active(const potr_internal_receiver *receiver, cplat_monotonic_time now);
static int is_monitor_candidate(const potr_internal_receiver *receiver, cplat_monotonic_time now);
static int receiver_monitor_precedes(const potr_internal_receiver *a, size_t a_index, const potr_internal_receiver *b,
                                     size_t b_index);
static void monitor_select_locked(potr_context *ctx, cplat_monotonic_time now);
static potr_internal_flow_stall_kind excluded_receiver_stall_kind(const potr_internal_receiver *receiver,
                                                                  cplat_monotonic_time now, uint32_t next_seq);
static potr_internal_send_limit_state monitoring_judge_receiver_limit(const potr_context *ctx,
                                                                      potr_internal_receiver *receiver,
                                                                      cplat_monotonic_time now, uint32_t next_seq,
                                                                      cplat_monotonic_time *limit_until);
static int monitoring_flow_suppressed_locked(potr_context *ctx, cplat_monotonic_time now, uint32_t next_seq,
                                             size_t *tracked, potr_internal_optional_monotonic_time *until,
                                             int *limit_stalled);

/* Doxygen コメントは、宣言に記載 */

uint8_t potr_internal_receiver_groups_locked(potr_context *ctx, cplat_monotonic_time now)
{
    potr_internal_receiver *receiver;
    uint8_t groups = (uint8_t)((1U << POTR_MAX_PATH_GROUP) - 1U);
    uint32_t payload_limit = 0U;
    int active = 0;

    if (ctx == NULL)
    {
        return 0U;
    }

    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        uint8_t receiver_groups = 0U;
        int health_timeout_order = 0;
        int i;

        if (receiver->active && ctx->health_timeout.control == POTR_TIME_CONTROL_VALUE &&
            !cplat_timespan_is_zero(ctx->health_timeout.value) &&
            monotonic_elapsed_compare(now, receiver->last_report_at, ctx->health_timeout.value,
                                      &health_timeout_order) == CPLAT_OK &&
            health_timeout_order >= 0)
        {
            deactivate_receiver(ctx, receiver, "report expired");
            (void)monotonic_add(receiver->last_report_at, ctx->health_timeout.value, &receiver->retired_at);
        }

        if (receiver_limits_payload(ctx, receiver, now) != 0 &&
            (payload_limit == 0U || receiver->payload_limit < payload_limit))
        {
            payload_limit = receiver->payload_limit;
        }

        if (!receiver->active)
        {
            continue;
        }

        active = 1;

        for (i = 0; i < ctx->n_path; i++)
        {
            uint8_t group = ctx->service.path_group[i];

            if (receiver->path_state[i] == POTR_PING_STATE_NORMAL && group >= 1U && group <= POTR_MAX_PATH_GROUP)
            {
                receiver_groups |= (uint8_t)(1U << (group - 1U));
            }
        }

        groups &= receiver_groups;
    }

    /* 期限の内に値の分かる受信者がいない間は、最後の値を残す。値が変わらない場合は書き込まない。 */
    if (payload_limit != 0U &&
        payload_limit != cplat_atomic_load_u32(&ctx->peer_payload_limit, CPLAT_MEMORY_ORDER_RELAXED))
    {
        cplat_atomic_store_u32(&ctx->peer_payload_limit, payload_limit, CPLAT_MEMORY_ORDER_RELEASE);
    }

    if (!active)
    {
        return 0U;
    }

    return groups;
}

/* Doxygen コメントは、宣言に記載 */

uint8_t potr_internal_receiver_groups_at_locked(potr_context *ctx, cplat_monotonic_time now)
{
    return potr_internal_receiver_groups_locked(ctx, now);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_receiver_retire_locked(potr_context *ctx, potr_internal_receiver *receiver, cplat_monotonic_time now)
{
    deactivate_receiver(ctx, receiver, "receiver retired");
    receiver->retired_at = now;
    potr_internal_optional_monotonic_time_clear(&receiver->flow_request_expires_at);
    receiver->flow_request_reasons = 0U;

    /* 活動中でも要求中でもないため、監視対象から外れ、送出上限も破棄される。 */
    monitor_select_locked(ctx, now);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_receiver_accept(potr_context *ctx, const potr_packet *packet, const uint8_t *wire_header)
{
    potr_internal_receiver *receiver;
    potr_internal_receiver *oldest = NULL;
    cplat_monotonic_time now;
    uint16_t wire_flags;
    int report;
    int flow;
    int monitoring;
    int is_new_receiver = 0;
    int need_query = 0;
    int ret = POTR_OK;
    uint32_t next_seq = 0U;
    potr_flow_control_state flow_state = POTR_FLOW_CONTROL_STATE_RESUME; /* フロー制御パケットの場合だけ参照する。 */
    uint32_t flow_send_limit = 0U;
    uint8_t flow_reasons = 0U;
    uint32_t observed_limit;
    uint16_t previous_limit;
    size_t count = 0U;
    size_t limit;

    if (ctx == NULL || packet == NULL || wire_header == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    report = packet->flags == POTR_FLAG_REPORT;
    flow = packet->flags == POTR_FLAG_FLOW_CONTROL;
    limit = ctx->service.max_peers;
    if (limit == 0U)
    {
        limit = POTR_DEFAULT_MAX_PEERS;
    }

    if (!report && !flow && packet->flags != POTR_FLAG_NACK)
    {
        return POTR_ERR_PROTOCOL;
    }

    /* ペイロードの形式が不正なフロー制御パケットと、受信側向けの問い合わせは破棄する。 */
    if (flow && (flow_control_payload_decode(packet, &flow_state, &flow_send_limit, &flow_reasons) != POTR_OK ||
                 flow_state == POTR_FLOW_CONTROL_STATE_QUERY))
    {
        return POTR_ERR_PROTOCOL;
    }

    /* seq_num は許可数の上限 (1 以上 = ack_num に送出上限がある、0 = ない)。ない場合の ack_num は 0 である。 */
    if (report && !receiver_report_is_well_formed(packet))
    {
        return POTR_ERR_PROTOCOL;
    }

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        return POTR_ERR_IO;
    }

    /* 余裕や未通知の基準に使う次に割り当てる DATA の通番を、callback_mutex を取得する前に読む。 */
    monitoring = is_monitoring_sender(ctx);
    if ((monitoring && report && packet->seq_num != 0U) || (!monitoring && ctx->service.type == POTR_TYPE_UNICAST))
    {
        next_seq = read_send_next_seq(ctx);
    }

    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

    /* 期限切れの受信者を無効にする副作用だけを使い、到達できるグループの集合はここでは使わないため、戻り値は明示的に破棄する。 */
    (void)potr_internal_receiver_groups_locked(ctx, now);

    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        if (receiver->session_id == packet->session_id && receiver->session_tv_sec == packet->session_tv_sec &&
            receiver->session_tv_nsec == packet->session_tv_nsec)
        {
            break;
        }

        int retired_order = 0;
        if (!receiver->active && (oldest == NULL || (monotonic_compare(receiver->retired_at, oldest->retired_at,
                                                                       &retired_order) == CPLAT_OK &&
                                                     retired_order < 0)))
        {
            oldest = receiver;
        }

        count++;
    }

    if (ctx->service.auth == POTR_AUTH_CERT && (receiver == NULL || !receiver->certificate.established))
    {
        cplat_local_lock_unlock(ctx->callback_mutex);
        return POTR_ERR_PROTOCOL;
    }

    if (receiver == NULL)
    {
        if (count < limit)
        {
            receiver = (potr_internal_receiver *)cplat_calloc(1U, sizeof(*receiver));
            if (receiver != NULL)
            {
                receiver->next = ctx->receivers;
                ctx->receivers = receiver;
            }
        }
        else if (oldest != NULL)
        {
            potr_internal_receiver *next = oldest->next;

            /* 監視対象だった項目を再利用する場合は、監視対象が変わったものとして一覧を送出し直す。 */
            if (oldest->flow_monitored)
            {
                ctx->flow_monitor_changed = 1;
            }

            receiver = oldest;
            memset(receiver, 0, sizeof(*receiver));
            receiver->next = next;
        }
        else
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                       "report[service_id=%" PRId64 "]: max_peers=%zu reached, dropping receiver session=%u",
                       ctx->service.service_id, limit, (unsigned)packet->session_id);
            cplat_local_lock_unlock(ctx->callback_mutex);
            return POTR_ERR_FULL;
        }

        if (receiver == NULL)
        {
            cplat_local_lock_unlock(ctx->callback_mutex);
            return POTR_ERR_OUT_OF_MEMORY;
        }

        receiver->retired_at = now;
        receiver->session_id = packet->session_id;
        receiver->session_tv_sec = packet->session_tv_sec;
        receiver->session_tv_nsec = packet->session_tv_nsec;
        is_new_receiver = 1;
    }

    memcpy(&wire_flags, wire_header + POTR_PACKET_FLAGS_OFFSET, sizeof(wire_flags));

    if ((cplat_ntoh16(wire_flags) & POTR_FLAG_ENCRYPTED) != 0U)
    {
        ret = potr_internal_replay_window_accept(&receiver->replay_window, packet);
    }

    if (ret == POTR_OK)
    {
        int handle_was_no_peer = 0;
        int handle_was_unnotified = 0;
        int limit_applied = 0; /* 受信報告またはフロー制御パケットで、送出上限の状態を設定した場合は 1 */
        uint32_t handle_base_seq = 0U;

        receiver->flow_last_packet_at = now;

        previous_limit = potr_internal_send_payload_limit(ctx, NULL);
        observed_limit = potr_internal_payload_limit_from_packet(&receiver->replay_window, packet, wire_header);
        if (observed_limit != 0U)
        {
            receiver->payload_limit = observed_limit;
        }

        /*
         * 受信者の最小値を計算し直すために呼ぶ。期限切れの処理は、この関数の先頭で済んでいる。
         * 期限切れになっていた受信者が戻った場合も反映するため、値が変わらなくても計算し直す。
         */
        (void)potr_internal_receiver_groups_locked(ctx, now);

        /* 送る大きさが変わると、監視対象の一覧を 1 個のパケットに収められる数が変わるため、選び直す。 */
        if (monitoring && potr_internal_send_payload_limit(ctx, NULL) != previous_limit)
        {
            monitor_select_locked(ctx, now);
        }

        if (!monitoring && ctx->service.type == POTR_TYPE_UNICAST)
        {
            uint64_t prev_handle;
            uint64_t prev_state;

            /* callback_mutex -> flow_limit_mutex。末端のロックの内側でほかのロックを取得しない。 */
            cplat_local_lock_lock(ctx->flow_limit_mutex, cplat_timespan_infinity());
            prev_handle = cplat_atomic_load_u64(&ctx->flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
            prev_state = prev_handle & POTR_FLOW_SEND_LIMIT_STATE_MASK;

            handle_was_no_peer = prev_state == POTR_FLOW_SEND_LIMIT_NO_PEER;
            handle_was_unnotified = prev_state == POTR_FLOW_SEND_LIMIT_UNNOTIFIED;
            handle_base_seq = (uint32_t)(prev_handle & 0xFFFFFFFFU);

            /* 受信者の管理表で追跡を始めた後は、ハンドル側の初期の幅を解除する。 */
            cplat_atomic_store_u64(&ctx->flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELEASE);
            cplat_local_lock_unlock(ctx->flow_limit_mutex);
        }

        if (report)
        {
            memcpy(receiver->path_state, packet->payload, POTR_MAX_PATH);
            receiver->last_report_at = now;
            receiver->active = 1;
            receiver->retired_at = (cplat_monotonic_time){0, 0};
            receiver->flow_report_max_allowance = packet->seq_num;
            ctx->report_received = 1;

            /*
             * multicast と broadcast では、受信報告の送出上限で余裕を更新して監視対象を選び直す。
             * 監視対象が保持している送出上限より先へ進んでいる場合は、受信報告による回復として更新する。
             * unicast では、未通知または相手なしの受信者の最初の通知として受理し、保持中なら先へ進んでいる場合だけ更新する。
             */
            if (monitoring)
            {
                if (packet->seq_num != 0U)
                {
                    /* 通番は循環するため、差を符号付きで見る。除外している受信者についても絶対値を更新する。 */
                    receiver->flow_margin = (int32_t)(packet->ack_num - next_seq);
                    receiver->flow_margin_known = 1;
                    receiver->flow_report_send_limit = packet->ack_num;
                    receiver->flow_report_limit_known = 1;

                    if (receiver->flow_margin <= 0)
                    {
                        receiver->flow_unexclude_pending = 0;
                        receiver->flow_unexclude_since_at = (cplat_monotonic_time){0, 0};
                    }
                }
                else
                {
                    receiver->flow_margin_known = 0;
                    receiver->flow_report_send_limit = 0U;
                    receiver->flow_report_limit_known = 0;
                    receiver->flow_unexclude_pending = 0;
                    receiver->flow_unexclude_since_at = (cplat_monotonic_time){0, 0};
                }

                monitor_select_locked(ctx, now);

                if (packet->seq_num != 0U && receiver->flow_monitored != 0)
                {
                    if ((receiver->flow_send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK) != POTR_FLOW_SEND_LIMIT_HELD)
                    {
                        /*
                         * 送出上限を保持していない監視対象 (破棄の後、または監視対象に選ばれた直後) に、
                         * 送出上限を載せた受信報告が届いた場合は、その値を送出上限として保持する。
                         */
                        receiver->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | (uint64_t)packet->ack_num;
                        receiver->flow_limit_received_at = now;
                        potr_internal_optional_monotonic_time_clear(&receiver->flow_limit_stalled_at);
                        cplat_atomic_store_i32(&ctx->flow_request_pending, 1, CPLAT_MEMORY_ORDER_RELEASE);
                    }
                    else
                    {
                        uint32_t held = (uint32_t)(receiver->flow_send_limit & 0xFFFFFFFFU);

                        if ((int32_t)(packet->ack_num - held) > 0)
                        {
                            receiver->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | (uint64_t)packet->ack_num;
                            receiver->flow_limit_received_at = now;
                            cplat_atomic_store_i32(&ctx->flow_request_pending, 1, CPLAT_MEMORY_ORDER_RELEASE);
                        }
                    }
                }
            }
            else if (ctx->service.type == POTR_TYPE_UNICAST && packet->seq_num != 0U)
            {
                uint64_t recv_state = receiver->flow_send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK;

                if (is_new_receiver || recv_state == POTR_FLOW_SEND_LIMIT_UNNOTIFIED ||
                    recv_state == POTR_FLOW_SEND_LIMIT_NO_PEER)
                {
                    potr_internal_optional_monotonic_time_set(&receiver->flow_first_limit_at, now);
                    receiver->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | (uint64_t)packet->ack_num;
                    receiver->flow_limit_received_at = now;
                    potr_internal_optional_monotonic_time_clear(&receiver->flow_limit_stalled_at);
                    cplat_atomic_store_i32(&ctx->flow_request_pending, 1, CPLAT_MEMORY_ORDER_RELEASE);
                    limit_applied = 1;
                }
                else if (recv_state == POTR_FLOW_SEND_LIMIT_HELD)
                {
                    uint32_t held = (uint32_t)(receiver->flow_send_limit & 0xFFFFFFFFU);

                    if ((int32_t)(packet->ack_num - held) > 0)
                    {
                        receiver->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | (uint64_t)packet->ack_num;
                        receiver->flow_limit_received_at = now;
                        cplat_atomic_store_i32(&ctx->flow_request_pending, 1, CPLAT_MEMORY_ORDER_RELEASE);
                    }
                }
            }
        }
        else if (flow)
        {
            int was_monitored = receiver->flow_monitored;

            if (flow_state == POTR_FLOW_CONTROL_STATE_UNLIMITED)
            {
                /* 上限なしは送出上限だけに作用する。有効な抑制の要求は取り消さない。 */
                receiver->flow_send_limit = monitoring ? 0U : POTR_FLOW_SEND_LIMIT_UNLIMITED;
                potr_internal_optional_monotonic_time_clear(&receiver->flow_limit_stalled_at);
                receiver->flow_limit_received_at = now;
                limit_applied = 1;
            }
            else
            {
                /* 要求の期限と理由は、必ず一組で変える。解除では、どちらも要求なしへ戻す。 */
                potr_internal_optional_monotonic_time_clear(&receiver->flow_request_expires_at);
                receiver->flow_request_reasons = 0U;

                if (flow_state == POTR_FLOW_CONTROL_STATE_SUPPRESS)
                {
                    cplat_monotonic_time expires_at;

                    if (monotonic_add(now, ctx->flow_control_config.request_lifetime, &expires_at) == CPLAT_OK)
                    {
                        potr_internal_optional_monotonic_time_set(&receiver->flow_request_expires_at, expires_at);
                        receiver->flow_request_reasons = flow_reasons;
                    }
                }

                /*
                 * 送出上限は、抑制の要求と解除のどちらでも上書きする。通番で表すため、重複して届いても判定は変わらない。
                 * 送出上限を運ばない印が立っている場合は、保持している送出上限を変えない。
                 * multicast と broadcast では、監視対象の受信者の送出上限だけを保持する。
                 */
                if ((flow_reasons & POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT) == 0U && (!monitoring || was_monitored))
                {
                    uint64_t old_state = receiver->flow_send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK;

                    if (is_new_receiver || old_state == POTR_FLOW_SEND_LIMIT_UNNOTIFIED ||
                        old_state == POTR_FLOW_SEND_LIMIT_NO_PEER)
                    {
                        potr_internal_optional_monotonic_time_set(&receiver->flow_first_limit_at, now);
                    }

                    receiver->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | (uint64_t)flow_send_limit;
                    receiver->flow_limit_received_at = now;
                    limit_applied = 1;
                }

                /*
                 * 監視対象でない受信者 (除外中を除く) から抑制の要求を受けた場合は、受信報告を待たずに候補にするため、
                 * 余裕を 0 として記録する。次の受信報告で上書きする。
                 * 理由が通信記録だけの要求は、受信が追い付いていないことを意味しない。余裕を記録せず、選び直しもしない。
                 */
                if (monitoring && !flow_request_is_trace_only(flow_reasons))
                {
                    if (!receiver->flow_excluded && !was_monitored && flow_state == POTR_FLOW_CONTROL_STATE_SUPPRESS)
                    {
                        receiver->flow_margin = 0;
                        receiver->flow_margin_known = 1;
                    }

                    monitor_select_locked(ctx, now);
                }
            }
        }
        else if (monitoring && !receiver->flow_excluded && !receiver->flow_monitored)
        {
            /*
             * 監視対象でない受信者 (除外中を除く) から NACK を受けた場合は、遅れの合図として余裕を 0 で記録し、
             * 次の受信報告を待たずに監視対象を選び直す。余裕の記録は次の受信報告で上書きする。
             */
            receiver->flow_margin = 0;
            receiver->flow_margin_known = 1;
            monitor_select_locked(ctx, now);
        }

        if (!monitoring && !limit_applied && ctx->service.type == POTR_TYPE_UNICAST)
        {
            uint64_t recv_state = receiver->flow_send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK;

            if (is_new_receiver || recv_state == POTR_FLOW_SEND_LIMIT_NO_PEER)
            {
                /*
                 * ハンドル側が未通知の間に最初のパケットを受けた場合は、セッションの最初の通番を引き継ぎ、
                 * 最初の通知までに初期の幅を超えないようにする。ハンドル側が相手なしだった場合と、
                 * 相手なしになった項目が戻る場合は、その時点で次に割り当てる通番を基準にする。
                 */
                uint32_t base_seq = (is_new_receiver && handle_was_unnotified) ? handle_base_seq : next_seq;

                receiver->flow_send_limit = POTR_FLOW_SEND_LIMIT_UNNOTIFIED | (uint64_t)base_seq;
                receiver->flow_limit_received_at = now;
                potr_internal_optional_monotonic_time_clear(&receiver->flow_limit_stalled_at);
                cplat_atomic_store_i32(&ctx->flow_request_pending, 1, CPLAT_MEMORY_ORDER_RELEASE);

                if (!is_new_receiver || handle_was_no_peer)
                {
                    need_query = 1;
                }
            }
        }
    }

    cplat_local_lock_unlock(ctx->callback_mutex);

    if (need_query != 0)
    {
        potr_internal_flow_control_send_query(ctx, NULL);
    }

    return ret;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_receiver_flow_suppressed(potr_context *ctx, cplat_monotonic_time now, uint32_t next_seq,
                                           size_t *tracked, potr_internal_optional_monotonic_time *until_out)
{
    potr_internal_receiver *receiver;
    size_t stopping_count = 0U;
    size_t tracked_count = 0U;
    size_t limit_reached_count = 0U;
    potr_internal_optional_monotonic_time earliest = potr_internal_optional_monotonic_time_none();
    int suppressed = 0;
    int monitoring;

    if (ctx == NULL || tracked == NULL || until_out == NULL)
    {
        return 0;
    }

    monitoring = type_uses_shared_destination(ctx->service.type);

    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

    /*
     * 受信報告が途絶えた受信者を活動中の数から先に外す副作用だけを使い、到達できるグループの集合はここでは
     * 使わないため、戻り値は明示的に破棄する。
     */
    (void)potr_internal_receiver_groups_locked(ctx, now);

    if (monitoring)
    {
        int limit_stalled = 0;

        suppressed = monitoring_flow_suppressed_locked(ctx, now, next_seq, tracked, until_out, &limit_stalled);
        cplat_local_lock_unlock(ctx->callback_mutex);
        ctx->flow_receiver_limit_stalled = limit_stalled;
        return suppressed;
    }

    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        cplat_monotonic_time limit_until = {0, 0};
        uint32_t allowance = 0U;
        int request_order = 0;
        int valid = receiver_refresh_request(receiver, now);
        potr_internal_send_limit_state limit_state;
        int stopping;
        potr_internal_optional_monotonic_time activity_at =
            potr_internal_optional_monotonic_time_some(receiver->flow_limit_received_at);
        uint64_t state;

        /* 片方向 unicast で最後の DATA 送出から有効期限以上途切れた場合、保持中の送出上限を初期の幅へ縮める。 */
        potr_internal_optional_monotonic_time idle_since = ctx->flow_last_data_send_at;
        int idle_elapsed_order = 0;

        if (!potr_internal_optional_monotonic_time_is_set(&idle_since))
        {
            idle_since = receiver->flow_first_limit_at;
        }

        if (potr_internal_optional_monotonic_time_is_set(&idle_since) &&
            monotonic_elapsed_compare(now, idle_since.value, ctx->flow_control_config.request_lifetime,
                                      &idle_elapsed_order) == CPLAT_OK &&
            idle_elapsed_order >= 0)
        {
            receiver->flow_send_limit = flow_send_limit_clamp_initial(receiver->flow_send_limit, next_seq);
        }

        if (monotonic_compare(receiver->flow_last_packet_at, activity_at.value, &request_order) == CPLAT_OK &&
            request_order > 0)
        {
            potr_internal_optional_monotonic_time_set(&activity_at, receiver->flow_last_packet_at);
        }

        if ((receiver->flow_send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK) == POTR_FLOW_SEND_LIMIT_UNNOTIFIED)
        {
            /* 最初の通知を受けないまま止まる場合、REPORT 等で期限を延ばさない。 */
            potr_internal_optional_monotonic_time_clear(&activity_at);
        }

        limit_state =
            flow_send_limit_judge(receiver->flow_send_limit, activity_at, &receiver->flow_limit_stalled_at, next_seq,
                                  now, ctx->flow_control_config.request_lifetime, &limit_until, &allowance);

        /* unicast で有効期限の間、相手から何も届かなかった場合は「相手なし」へ遷移する。 */
        if (limit_state == POTR_SEND_LIMIT_EXPIRED)
        {
            receiver->flow_send_limit = POTR_FLOW_SEND_LIMIT_NO_PEER;
            potr_internal_optional_monotonic_time_clear(&receiver->flow_limit_stalled_at);
        }

        stopping = valid || limit_state == POTR_SEND_LIMIT_REACHED;

        if (limit_state == POTR_SEND_LIMIT_REACHED)
        {
            limit_reached_count++;
        }

        /* 要求、未通知、または送出上限が残っている間は、送出のたびに判定し直す必要がある。 */
        state = receiver->flow_send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK;
        if (valid || state == POTR_FLOW_SEND_LIMIT_UNNOTIFIED || state == POTR_FLOW_SEND_LIMIT_HELD)
        {
            tracked_count++;
        }

        if (stopping)
        {
            stopping_count++;

            if (valid)
            {
                monotonic_keep_earliest(receiver->flow_request_expires_at.value, &earliest);
            }

            if (limit_state == POTR_SEND_LIMIT_REACHED)
            {
                monotonic_keep_earliest(limit_until, &earliest);
            }
        }
    }

    cplat_local_lock_unlock(ctx->callback_mutex);
    ctx->flow_receiver_limit_stalled = (limit_reached_count != 0U);

    if (stopping_count != 0U)
    {
        suppressed = 1;
    }

    *tracked = tracked_count;
    *until_out = earliest;

    return suppressed;
}

/* Doxygen コメントは、宣言に記載 */

size_t potr_internal_receiver_monitor_list(potr_context *ctx, cplat_monotonic_time now,
                                           potr_internal_packet_session_hdr *list, size_t capacity, int *changed)
{
    potr_internal_receiver *receiver;
    size_t count = 0U;
    int unnotified = 0;

    if (ctx == NULL || list == NULL || changed == NULL)
    {
        return 0U;
    }

    *changed = 0;

    if (!is_monitoring_sender(ctx))
    {
        return 0U;
    }

    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

    /*
     * 受信報告が途絶えた受信者を活動中の数から先に外す副作用だけを使い、到達できるグループの集合はここでは
     * 使わないため、戻り値は明示的に破棄する。
     */
    (void)potr_internal_receiver_groups_locked(ctx, now);

    /* 活動中の受信者の増減と、抑制の要求の期限の経過を反映するため、選び直す。 */
    monitor_select_locked(ctx, now);

    for (receiver = ctx->receivers; receiver != NULL && count < capacity; receiver = receiver->next)
    {
        if (receiver->flow_monitored)
        {
            if (receiver->flow_send_limit == 0U)
            {
                unnotified = 1;
            }

            list[count].service_id = 0;
            list[count].session_id = receiver->session_id;
            list[count].session_tv_sec = receiver->session_tv_sec;
            list[count].session_tv_nsec = receiver->session_tv_nsec;
            count++;
        }
    }

    cplat_atomic_store_i32(&ctx->flow_monitor_unnotified, unnotified, CPLAT_MEMORY_ORDER_RELEASE);
    *changed = ctx->flow_monitor_changed;
    ctx->flow_monitor_changed = 0;

    cplat_local_lock_unlock(ctx->callback_mutex);

    return count;
}

/* Doxygen コメントは、宣言に記載 */

static int monotonic_compare(cplat_monotonic_time left, cplat_monotonic_time right, int *order_out)
{
    return cplat_monotonic_time_compare(&left, &right, order_out);
}

/* Doxygen コメントは、宣言に記載 */

static int monotonic_is_after(cplat_monotonic_time left, cplat_monotonic_time right)
{
    int order = 0;
    return monotonic_compare(left, right, &order) == CPLAT_OK && order > 0;
}

/* Doxygen コメントは、宣言に記載 */

static int optional_monotonic_is_after(potr_internal_optional_monotonic_time left, cplat_monotonic_time right)
{
    return potr_internal_optional_monotonic_time_is_set(&left) && monotonic_is_after(left.value, right);
}

/* Doxygen コメントは、宣言に記載 */

static void monotonic_keep_earliest(cplat_monotonic_time candidate, potr_internal_optional_monotonic_time *earliest)
{
    int order = 0;
    if (!potr_internal_optional_monotonic_time_is_set(earliest) ||
        (monotonic_compare(candidate, earliest->value, &order) == CPLAT_OK && order < 0))
    {
        potr_internal_optional_monotonic_time_set(earliest, candidate);
    }
}

/* Doxygen コメントは、宣言に記載 */

static int monotonic_add(cplat_monotonic_time start, cplat_timespan duration, cplat_monotonic_time *deadline_out)
{
    return cplat_monotonic_time_add_timespan(&start, &duration, deadline_out);
}

/* Doxygen コメントは、宣言に記載 */

static int monotonic_elapsed_compare(cplat_monotonic_time now, cplat_monotonic_time start, cplat_timespan duration,
                                     int *order_out)
{
    cplat_timespan elapsed = {0, 0};

    if (cplat_monotonic_time_difference(&now, &start, &elapsed) != CPLAT_OK)
    {
        return CPLAT_ERR_INVALID_ARGUMENT;
    }

    return cplat_timespan_compare(&elapsed, &duration, order_out);
}

/*
 * 受信者を活動中から外す。除外はこの時点で解き、同じセッションの受信報告が再開したときに引き継がせない。
 * callback_mutex を保持して呼ぶ。
 */
static void deactivate_receiver(const potr_context *ctx, potr_internal_receiver *receiver, const char *reason)
{
    receiver->active = 0;
    receiver->flow_unexclude_pending = 0;
    receiver->flow_unexclude_since_at = (cplat_monotonic_time){0, 0};

    if (receiver->flow_excluded)
    {
        receiver->flow_excluded = 0;
        receiver->flow_stall_accum = cplat_timespan_zero();
        receiver->flow_stall_accum_decay_remainder = 0U;
        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "flow_control[service_id=%" PRId64 "]: receiver session=%u unexcluded (%s)",
                   ctx->service.service_id, (unsigned)receiver->session_id, reason);
    }
}

/*
 * 送る大きさを合わせる受信者かを返す。
 * 受信報告を送らない構成の受信者も数えるため、最後に何らかのパケットが届いた時刻で、監視の期限を判定する。
 */
static int receiver_limits_payload(const potr_context *ctx, const potr_internal_receiver *receiver,
                                   cplat_monotonic_time now)
{
    int timeout_order = 0;

    if (receiver->payload_limit == 0U)
    {
        return 0;
    }

    if (receiver->active || ctx->health_timeout.control != POTR_TIME_CONTROL_VALUE ||
        cplat_timespan_is_zero(ctx->health_timeout.value))
    {
        return 1;
    }

    return monotonic_elapsed_compare(now, receiver->flow_last_packet_at, ctx->health_timeout.value, &timeout_order) !=
               CPLAT_OK ||
           timeout_order < 0;
}

/* multicast と broadcast の送信者かどうかを返す。監視対象を選ぶのは、この送信者だけである。 */
static int is_monitoring_sender(const potr_context *ctx)
{
    return is_shared_destination_sender(ctx->service.type, ctx->role);
}

/*
 * 次に割り当てる DATA の通番を読む。send_window は送信スレッドが更新するため、send_window_mutex の下で読む。
 * callback_mutex を保持せずに呼ぶ (send_window_mutex と callback_mutex を重ねて保持しない)。
 */
static uint32_t read_send_next_seq(const potr_context *ctx)
{
    uint32_t next_seq;

    cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());
    next_seq = ctx->send_window.next_seq;
    cplat_local_lock_unlock(ctx->send_window_mutex);

    return next_seq;
}

/*
 * 期限が経過した抑制の要求を、要求なし (期限は未設定、理由は 0) へ戻す。
 * 有効な要求がある場合は 1、ない場合は 0 を返す。callback_mutex を保持して呼ぶ。
 */
static int receiver_refresh_request(potr_internal_receiver *receiver, cplat_monotonic_time now)
{
    if (optional_monotonic_is_after(receiver->flow_request_expires_at, now))
    {
        return 1;
    }

    potr_internal_optional_monotonic_time_clear(&receiver->flow_request_expires_at);
    receiver->flow_request_reasons = 0U;

    return 0;
}

/*
 * 受信者の現在の状態を、積算の判定で使う区分へ分ける。limit_reached には、送出上限に達しているかを渡す。
 * callback_mutex を保持して呼ぶ。
 */
static potr_internal_flow_stall_kind receiver_stall_kind(const potr_internal_receiver *receiver,
                                                         cplat_monotonic_time now, int limit_reached)
{
    int request_valid = optional_monotonic_is_after(receiver->flow_request_expires_at, now);

    return flow_stall_classify(request_valid || limit_reached, request_valid, receiver->flow_request_reasons);
}

/*
 * フロー制御の判定で活動中として数える受信者かどうかを返す。受信報告によって活動中と判定している受信者と、
 * 有効な抑制の要求を送ってきている受信者である。callback_mutex を保持して呼ぶ。
 */
static int receiver_counted_active(const potr_internal_receiver *receiver, cplat_monotonic_time now)
{
    return receiver->active || optional_monotonic_is_after(receiver->flow_request_expires_at, now);
}

/*
 * 監視対象の候補かどうかを返す。除外していない活動中の受信者で、余裕の記録と 1 以上の許可数の上限があるもの。
 * 許可数の上限が 0 (送出上限なし、または未受信) の受信者は送出上限を知らせないため、候補から外す。
 * callback_mutex を保持して呼ぶ。
 */
static int is_monitor_candidate(const potr_internal_receiver *receiver, cplat_monotonic_time now)
{
    return !receiver->flow_excluded && receiver_counted_active(receiver, now) && receiver->flow_margin_known &&
           receiver->flow_report_max_allowance != 0U;
}

/*
 * 監視対象の優先順位で、a が b より先であれば 1、そうでなければ 0 を返す。
 * 1. 余裕が小さい順
 * 2. 現在の監視対象を優先
 * 3. 監視対象でなくなってからの時間が長い順 (一度も監視対象になっていない受信者を最優先)
 * 4. 管理表の順 (index が小さいほう)
 */
static int receiver_monitor_precedes(const potr_internal_receiver *a, size_t a_index, const potr_internal_receiver *b,
                                     size_t b_index)
{
    if (a->flow_margin != b->flow_margin)
    {
        return a->flow_margin < b->flow_margin;
    }

    if (a->flow_monitored != b->flow_monitored)
    {
        return a->flow_monitored > b->flow_monitored;
    }

    if (!a->flow_monitored)
    {
        if (a->flow_ever_monitored != b->flow_ever_monitored)
        {
            return !a->flow_ever_monitored;
        }

        if (a->flow_ever_monitored)
        {
            int order = 0;
            if (monotonic_compare(a->flow_unmonitored_at, b->flow_unmonitored_at, &order) == CPLAT_OK && order != 0)
            {
                return order < 0;
            }
        }
    }

    return a_index < b_index;
}

/*
 * 監視対象を選び直す。候補を優先順に並べ、先頭から「2 ÷ 許可数の上限」を足した合計が予算
 * (flow_control_feedback_percent ÷ 100) 以下である最大の数を求め、下限と上限、候補の数に収めた台数を監視対象にする。
 * 監視対象から外れた受信者の送出上限は破棄し、外れた時刻を記録する。
 * 監視対象が変わった場合は ctx->flow_monitor_changed を 1 にする。callback_mutex を保持して呼ぶ。
 */
static void monitor_select_locked(potr_context *ctx, cplat_monotonic_time now)
{
    potr_internal_receiver *ordered[POTR_FLOW_CONTROL_MONITORED_RECEIVER_MAX];
    potr_internal_receiver *receiver;
    potr_internal_receiver *cut_receiver = NULL;
    size_t cut_index = 0U;
    size_t candidate_count = 0U;
    size_t max_limit;
    size_t ordered_count = 0U;
    size_t budget_count = 0U;
    size_t target;
    size_t picked;
    size_t index;
    uint32_t feedback_percent;
    uint64_t budget;
    uint64_t cost_sum = 0U;
    int budget_exceeded = 0;
    const uint32_t packet_limit =
        (uint32_t)potr_internal_plaintext_limit(ctx, potr_internal_send_payload_limit(ctx, NULL));

    if (!is_monitoring_sender(ctx))
    {
        return;
    }

    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        if (is_monitor_candidate(receiver, now))
        {
            candidate_count++;
        }
    }

    feedback_percent = ctx->flow_control_config.feedback_percent;
    if (feedback_percent == 0U)
    {
        feedback_percent = (uint32_t)POTR_DEFAULT_FLOW_CONTROL_FEEDBACK_PERCENT;
    }

    budget = (uint64_t)feedback_percent * POTR_FLOW_MONITOR_BUDGET_PER_PERCENT;

    /* 候補から最大でも 1 パケット上限 (64 と、1 個のパケットに収まる数、候補数の最小値) までを優先順に抽出する。 */
    max_limit = flow_monitor_count(candidate_count, POTR_FLOW_CONTROL_MONITORED_RECEIVER_MAX,
                                   POTR_FLOW_CONTROL_MONITORED_RECEIVER_MAX, packet_limit);

    for (picked = 0U; picked < max_limit; picked++)
    {
        potr_internal_receiver *best = NULL;
        size_t best_index = 0U;

        for (receiver = ctx->receivers, index = 0U; receiver != NULL; receiver = receiver->next, index++)
        {
            if (!is_monitor_candidate(receiver, now))
            {
                continue;
            }

            if (cut_receiver != NULL && !receiver_monitor_precedes(cut_receiver, cut_index, receiver, index))
            {
                continue;
            }

            if (best == NULL || receiver_monitor_precedes(receiver, index, best, best_index))
            {
                best = receiver;
                best_index = index;
            }
        }

        if (best == NULL)
        {
            break;
        }

        ordered[ordered_count++] = best;
        cut_receiver = best;
        cut_index = best_index;

        if (!budget_exceeded)
        {
            uint64_t cost = flow_monitor_receiver_cost(best->flow_report_max_allowance);

            /* 切り捨てで求めた通知の見込みの累積和が予算以下である間だけ予算内の台数へ数える。 */
            if (cost <= budget && cost_sum <= budget - cost)
            {
                cost_sum += cost;
                budget_count++;
            }
            else
            {
                budget_exceeded = 1;
            }
        }
    }

    target = flow_monitor_count(candidate_count, budget_count, ctx->flow_control_config.monitored_receiver_count,
                                packet_limit);
    if (target > ordered_count)
    {
        target = ordered_count;
    }

    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        int selected = 0;

        for (picked = 0U; picked < target; picked++)
        {
            if (ordered[picked] == receiver)
            {
                selected = 1;
                break;
            }
        }

        if (selected == receiver->flow_monitored)
        {
            continue;
        }

        receiver->flow_monitored = selected;
        receiver->flow_ever_monitored = 1;
        ctx->flow_monitor_changed = 1;

        if (selected)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                       "flow_control[service_id=%" PRId64 "]: receiver session=%u selected as monitored (margin=%d)",
                       ctx->service.service_id, (unsigned)receiver->session_id, (int)receiver->flow_margin);
        }
        else
        {
            /* 監視対象から外れた受信者の送出上限は、送信者が使わないため破棄し、外れた時刻を記録する。 */
            receiver->flow_unmonitored_at = now;
            receiver->flow_send_limit = 0U;
            potr_internal_optional_monotonic_time_clear(&receiver->flow_limit_stalled_at);
            POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                       "flow_control[service_id=%" PRId64 "]: receiver session=%u is no longer monitored",
                       ctx->service.service_id, (unsigned)receiver->session_id);
        }
    }
}

/*
 * 除外している受信者の現在の状態を、積算の判定で使う区分へ分ける。活動中でない場合は、止める状態として扱わない。
 * 送出上限は、受信報告に載った値で判定する。callback_mutex を保持して呼ぶ。
 */
static potr_internal_flow_stall_kind excluded_receiver_stall_kind(const potr_internal_receiver *receiver,
                                                                  cplat_monotonic_time now, uint32_t next_seq)
{
    if (!receiver->active)
    {
        return POTR_FLOW_STALL_NONE;
    }

    return receiver_stall_kind(receiver, now,
                               receiver->flow_report_limit_known &&
                                   (int32_t)(receiver->flow_report_send_limit - next_seq) <= 0);
}

/*
 * multicast と broadcast の受信者 1 件について、保持中の送出上限を判定し、期限切れなら破棄する。
 * 同じ (now, next_seq) に対してべき等である。callback_mutex を保持して呼ぶ。
 */
static potr_internal_send_limit_state monitoring_judge_receiver_limit(const potr_context *ctx,
                                                                      potr_internal_receiver *receiver,
                                                                      cplat_monotonic_time now, uint32_t next_seq,
                                                                      cplat_monotonic_time *limit_until)
{
    uint32_t allowance = 0U;
    cplat_monotonic_time activity_at;
    potr_internal_send_limit_state limit_state;

    if (receiver->flow_send_limit == 0U)
    {
        potr_internal_optional_monotonic_time_clear(&receiver->flow_limit_stalled_at);
        return POTR_SEND_LIMIT_OPEN;
    }

    /*
     * 相手から何らかのパケット (フロー制御パケット、受信報告、NACK) が届いている間は破棄しない。
     * 何も届かない場合だけ、有効期限の経過後に送出上限を破棄する。
     */
    activity_at = receiver->flow_limit_received_at;

    {
        int order = 0;
        if (monotonic_compare(receiver->flow_last_packet_at, activity_at, &order) == CPLAT_OK && order > 0)
        {
            activity_at = receiver->flow_last_packet_at;
        }
    }

    limit_state =
        flow_send_limit_judge(receiver->flow_send_limit, potr_internal_optional_monotonic_time_some(activity_at),
                              &receiver->flow_limit_stalled_at, next_seq, now,
                              ctx->flow_control_config.request_lifetime, limit_until, &allowance);

    if (limit_state == POTR_SEND_LIMIT_EXPIRED)
    {
        receiver->flow_send_limit = 0U;
        potr_internal_optional_monotonic_time_clear(&receiver->flow_limit_stalled_at);
    }

    return limit_state;
}

/*
 * multicast と broadcast の送信者について、積算、除外、除外の解除、および止める判定を行う。
 * callback_mutex を保持して呼ぶ。
 */
static int monitoring_flow_suppressed_locked(potr_context *ctx, cplat_monotonic_time now, uint32_t next_seq,
                                             size_t *tracked, potr_internal_optional_monotonic_time *until,
                                             int *limit_stalled)
{
    potr_internal_receiver *receiver;
    cplat_timespan grace = ctx->flow_control_config.grace;
    cplat_timespan unexclude_span = {0, 0};
    int64_t grace_ns = 0;
    cplat_timespan elapsed = {0, 0};
    int grace_compare = 0;
    potr_internal_optional_monotonic_time earliest = potr_internal_optional_monotonic_time_none();
    size_t active_count = 0U;
    size_t excluded_count = 0U;
    size_t excluded_limit;
    size_t stopping_count = 0U;
    size_t tracked_count = 0U;
    size_t limit_reached_count = 0U;
    int prev_stalled = 0;
    int exclusion_changed = 0;
    size_t previous_stopping_count = 0U;
    size_t current_stopping_count = 0U;
    int previous_all_slow;
    int current_all_slow;

    if (cplat_timespan_is_zero(grace))
    {
        (void)cplat_timespan_from_milliseconds((int64_t)POTR_DEFAULT_FLOW_CONTROL_GRACE_MS, &grace);
    }

    (void)cplat_timespan_to_nanoseconds(&grace, &grace_ns);
    (void)cplat_timespan_from_nanoseconds(grace_ns * (int64_t)POTR_FLOW_UNEXCLUDE_GRACE_MULTIPLIER, &unexclude_span);

    /*
     * wait_flow_resume() は、取り出し済み DATA を保持したまま次の判定まで待つ。
     * したがって前回「止める」を返した後の区間は、起床の遅れも含めて停止時間である。
     * close 開始後は呼び出し元がこの判定を通らず、スレッド終了・致命的エラーでは待機から抜ける。
     */
    if (ctx->flow_judge_has_last != 0)
    {
        if (cplat_monotonic_time_difference(&now, &ctx->flow_judge_last_at, &elapsed) != CPLAT_OK)
        {
            elapsed = cplat_timespan_zero();
        }

        prev_stalled = ctx->flow_judge_last_suppressed;
    }

    /* 積算を変える前に前回と今回の停止数を求める。除外中の送出上限は REPORT の値で判定する。 */
    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        cplat_monotonic_time limit_until = {0, 0};
        potr_internal_flow_stall_kind stall;

        /* 期限が経過した要求をここで取り消す。以後の走査は期限だけで判定するため、結果は使わない。 */
        (void)receiver_refresh_request(receiver, now);

        if (receiver->active)
        {
            active_count++;
        }

        if (receiver->flow_last_stall == POTR_FLOW_STALL_COUNTED)
        {
            previous_stopping_count++;
        }

        if (receiver->flow_excluded)
        {
            stall = excluded_receiver_stall_kind(receiver, now, next_seq);
        }
        else
        {
            stall = receiver_stall_kind(receiver, now,
                                        monitoring_judge_receiver_limit(ctx, receiver, now, next_seq, &limit_until) ==
                                            POTR_SEND_LIMIT_REACHED);
        }

        if (stall == POTR_FLOW_STALL_COUNTED)
        {
            current_stopping_count++;
        }
    }

    excluded_limit = flow_excluded_limit(active_count, ctx->flow_control_config.excluded_receiver_count,
                                         ctx->flow_control_config.excluded_receiver_percent);
    previous_all_slow = previous_stopping_count > excluded_limit;
    current_all_slow = current_stopping_count > excluded_limit;

    /* 第 1 走査: 除外の解除と、直前の区間の積算。全体が遅い区間は加算も減算もしない。 */
    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        if (receiver->flow_excluded)
        {
            int inactive = !receiver->active;
            int ahead = receiver->flow_report_limit_known && (int32_t)(receiver->flow_report_send_limit - next_seq) > 0;
            int recovered = 0;

            if (!inactive && ahead)
            {
                if (!receiver->flow_unexclude_pending)
                {
                    receiver->flow_unexclude_pending = 1;
                    receiver->flow_unexclude_since_at = now;
                }
                else
                {
                    int elapsed_order = 0;
                    if (monotonic_elapsed_compare(now, receiver->flow_unexclude_since_at, unexclude_span,
                                                  &elapsed_order) == CPLAT_OK &&
                        elapsed_order >= 0)
                    {
                        recovered = 1;
                    }
                }
            }
            else
            {
                receiver->flow_unexclude_pending = 0;
                receiver->flow_unexclude_since_at = (cplat_monotonic_time){0, 0};
            }

            if (inactive || recovered)
            {
                receiver->flow_excluded = 0;
                receiver->flow_stall_accum = cplat_timespan_zero();
                receiver->flow_stall_accum_decay_remainder = 0U;
                receiver->flow_unexclude_pending = 0;
                receiver->flow_unexclude_since_at = (cplat_monotonic_time){0, 0};
                exclusion_changed = 1;
                const char *reason = "report limit recovered";

                if (inactive)
                {
                    reason = "receiver inactive (report expired)";
                }

                POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                           "flow_control[service_id=%" PRId64 "]: receiver session=%u unexcluded (%s)",
                           ctx->service.service_id, (unsigned)receiver->session_id, reason);
            }
            else
            {
                excluded_count++;
            }

            /* 除外を解いた項目も直前は除外中なので、この区間は積算しない。 */
            continue;
        }

        /* 通信記録だけを理由とする要求で止まっていた区間は、加算も減算もしない。 */
        if (!previous_all_slow && receiver->flow_last_stall != POTR_FLOW_STALL_HELD)
        {
            receiver->flow_stall_accum =
                flow_stall_accum_update(receiver->flow_stall_accum, elapsed,
                                        prev_stalled && receiver->flow_last_stall == POTR_FLOW_STALL_COUNTED,
                                        &receiver->flow_stall_accum_decay_remainder);
        }
    }

    /*
     * 第 2 走査: 猶予時間に達した受信者を、除外する数の上限に達するまで除外する。
     * 上限の適用前に積算を切り詰めずに比較することで、同じ判定で複数台が達した場合に、
     * 先に達した受信者 (積算が大きい順、同じなら管理表の順) から除外する。
     */
    excluded_limit = flow_excluded_limit(active_count, ctx->flow_control_config.excluded_receiver_count,
                                         ctx->flow_control_config.excluded_receiver_percent);

    while (!previous_all_slow && !current_all_slow && excluded_count < excluded_limit)
    {
        potr_internal_receiver *victim = NULL;

        for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
        {
            cplat_monotonic_time limit_until = {0, 0};

            if (receiver->flow_excluded ||
                cplat_timespan_compare(&receiver->flow_stall_accum, &grace, &grace_compare) != CPLAT_OK ||
                grace_compare < 0)
            {
                continue;
            }

            /* 止める状態でない受信者と、通信記録だけを理由とする要求で止まっている受信者は、除外しない。 */
            if (receiver_stall_kind(receiver, now,
                                    monitoring_judge_receiver_limit(ctx, receiver, now, next_seq, &limit_until) ==
                                        POTR_SEND_LIMIT_REACHED) != POTR_FLOW_STALL_COUNTED)
            {
                continue;
            }

            if (victim == NULL || (cplat_timespan_compare(&receiver->flow_stall_accum, &victim->flow_stall_accum,
                                                          &grace_compare) == CPLAT_OK &&
                                   grace_compare > 0))
            {
                victim = receiver;
            }
        }

        if (victim == NULL)
        {
            break;
        }

        victim->flow_excluded = 1;
        victim->flow_stall_accum = grace;
        victim->flow_stall_accum_decay_remainder = 0U;
        victim->flow_unexclude_pending = 0;
        victim->flow_unexclude_since_at = (cplat_monotonic_time){0, 0};
        excluded_count++;
        exclusion_changed = 1;

        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "flow_control[service_id=%" PRId64 "]: receiver session=%u excluded",
                   ctx->service.service_id, (unsigned)victim->session_id);
    }

    if (exclusion_changed)
    {
        if (is_monitoring_sender(ctx))
        {
            monitor_select_locked(ctx, now);
        }
        else
        {
            for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
            {
                if (receiver->flow_excluded && receiver->flow_monitored)
                {
                    receiver->flow_monitored = 0;
                    receiver->flow_ever_monitored = 1;
                    receiver->flow_unmonitored_at = now;
                    receiver->flow_send_limit = 0U;
                    potr_internal_optional_monotonic_time_clear(&receiver->flow_limit_stalled_at);
                    ctx->flow_monitor_changed = 1;
                }
            }
        }
    }

    /* 第 3 走査: 積算の上限の丸め、止める状態の集計、追跡対象の集計、および次の判定時刻の算出。 */
    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        cplat_monotonic_time limit_until = {0, 0};
        potr_internal_send_limit_state limit_state;
        int valid;
        int stopping;

        if (receiver->flow_excluded)
        {
            receiver->flow_last_stall = excluded_receiver_stall_kind(receiver, now, next_seq);

            /* 除外中の受信者は、除外を解く条件を判定し続けるため tracked に数える。 */
            tracked_count++;
            continue;
        }

        /* 除外の上限に達して除外されなかった受信者の積算は、猶予時間を上限として保持する。 */
        if (cplat_timespan_compare(&receiver->flow_stall_accum, &grace, &grace_compare) == CPLAT_OK &&
            grace_compare > 0)
        {
            receiver->flow_stall_accum = grace;
            receiver->flow_stall_accum_decay_remainder = 0U;
        }

        limit_state = monitoring_judge_receiver_limit(ctx, receiver, now, next_seq, &limit_until);
        valid = optional_monotonic_is_after(receiver->flow_request_expires_at, now);
        stopping = valid || limit_state == POTR_SEND_LIMIT_REACHED;
        receiver->flow_last_stall = receiver_stall_kind(receiver, now, limit_state == POTR_SEND_LIMIT_REACHED);

        if (limit_state == POTR_SEND_LIMIT_REACHED)
        {
            limit_reached_count++;
        }

        /* 要求、送出上限、または 0 でない積算が残っている間は、送出のたびに判定し直す必要がある。 */
        if (valid || receiver->flow_send_limit != 0U || !cplat_timespan_is_zero(receiver->flow_stall_accum))
        {
            tracked_count++;
        }

        if (stopping)
        {
            stopping_count++;

            if (valid)
            {
                monotonic_keep_earliest(receiver->flow_request_expires_at.value, &earliest);
            }

            if (limit_state == POTR_SEND_LIMIT_REACHED)
            {
                monotonic_keep_earliest(limit_until, &earliest);
            }

            /* まだ除外できる余地がある場合は、積算が猶予時間に達しうる時刻より後まで待たないようにする。 */
            if (!current_all_slow && excluded_count < excluded_limit &&
                receiver->flow_last_stall == POTR_FLOW_STALL_COUNTED)
            {
                cplat_timespan remaining = {0, 0};
                cplat_monotonic_time exclude_at;

                if (cplat_timespan_compare(&grace, &receiver->flow_stall_accum, &grace_compare) == CPLAT_OK &&
                    grace_compare > 0 &&
                    cplat_timespan_subtract(&grace, &receiver->flow_stall_accum, &remaining) == CPLAT_OK &&
                    monotonic_add(now, remaining, &exclude_at) == CPLAT_OK)
                {
                    monotonic_keep_earliest(exclude_at, &earliest);
                }
            }
        }
    }

    ctx->flow_judge_last_at = now;
    ctx->flow_judge_has_last = 1;
    ctx->flow_judge_last_suppressed = (stopping_count != 0U) ? 1 : 0;

    *limit_stalled = (limit_reached_count != 0U);
    *tracked = tracked_count;
    *until = earliest;

    return (stopping_count != 0U) ? 1 : 0;
}
