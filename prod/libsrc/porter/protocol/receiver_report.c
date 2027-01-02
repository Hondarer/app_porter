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
static int has_range_only(const potr_context *ctx, const potr_internal_receiver *receiver);
static int receiver_limits_payload(const potr_context *ctx, const potr_internal_receiver *receiver,
                                   cplat_monotonic_time now);
static uint32_t read_send_next_seq(const potr_context *ctx);
static int receiver_refresh_request(potr_internal_receiver *receiver, cplat_monotonic_time now);
static potr_internal_flow_stall_kind receiver_stall_kind(const potr_internal_receiver *receiver,
                                                         cplat_monotonic_time now, int limit_reached);
static int is_at_send_limit(const potr_internal_receiver *receiver, uint32_t next_seq);
static int is_idle_receiver(const potr_internal_receiver *receiver, cplat_monotonic_time now, uint32_t next_seq);
static int is_idle_unknown(const potr_internal_receiver *receiver, cplat_monotonic_time now, uint32_t next_seq);
static size_t insert_query_target(potr_internal_packet_session_hdr *list, uint32_t *keys, size_t first, size_t count,
                                  size_t capacity, const potr_internal_receiver *receiver, uint32_t key);
static void apply_send_limit(potr_context *ctx, potr_internal_receiver *receiver, uint32_t send_limit,
                             cplat_monotonic_time now);
static void apply_reported_limit(potr_context *ctx, potr_internal_receiver *receiver, uint32_t send_limit,
                                 cplat_monotonic_time now);
static potr_internal_receiver *find_receiver(const potr_context *ctx, const potr_internal_packet_session_hdr *session);
static int is_close_target(const potr_internal_receiver *receiver);
static int is_all_confirmed(const potr_internal_receiver *receiver, uint32_t next_seq);
static void fill_session(const potr_internal_receiver *receiver, potr_internal_packet_session_hdr *session);
static potr_internal_flow_stall_kind excluded_receiver_stall_kind(const potr_internal_receiver *receiver,
                                                                  cplat_monotonic_time now, uint32_t next_seq);
static potr_internal_send_limit_state
judge_shared_receiver_limit(const potr_context *ctx, potr_internal_receiver *receiver, cplat_monotonic_time now,
                            uint32_t next_seq, cplat_monotonic_time *limit_until, uint32_t *allowance);
static size_t idle_receiver_count(const potr_context *ctx, cplat_monotonic_time now, uint32_t next_seq);
static int shared_flow_suppressed_locked(potr_context *ctx, cplat_monotonic_time now, uint32_t next_seq,
                                         size_t *tracked, potr_internal_optional_monotonic_time *until,
                                         int *limit_stalled, uint32_t *allowance_out);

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

        if ((receiver->active || has_range_only(ctx, receiver) != 0) &&
            ctx->health_timeout.control == POTR_TIME_CONTROL_VALUE &&
            !cplat_timespan_is_zero(ctx->health_timeout.value))
        {
            /* 受信報告がまだ届いていない受信者は、最後に何らかのパケットが届いた時刻から数える。 */
            const cplat_monotonic_time last_at =
                receiver->active ? receiver->last_report_at : receiver->flow_last_packet_at;

            if (monotonic_elapsed_compare(now, last_at, ctx->health_timeout.value, &health_timeout_order) == CPLAT_OK &&
                health_timeout_order >= 0)
            {
                deactivate_receiver(ctx, receiver, "report expired");
                (void)monotonic_add(last_at, ctx->health_timeout.value, &receiver->retired_at);
            }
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
    int is_shared;
    int is_new_receiver = 0;
    int need_query = 0;
    int ret = POTR_OK;
    uint32_t next_seq = 0U;
    potr_flow_control_state flow_state = POTR_FLOW_CONTROL_STATE_RESUME; /* フロー制御パケットの場合だけ参照する。 */
    uint32_t flow_send_limit = 0U;
    uint8_t flow_reasons = 0U;
    uint32_t observed_limit;
    potr_internal_undelivered_reason undelivered_reason = POTR_UNDELIVERED_REASON_SKIPPED;
    uint32_t confirmed_seq = 0U;
    potr_peer_id undelivered_peer_id = POTR_PEER_NA;
    int has_undelivered = 0;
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

    /* 形式が不正なフロー制御パケットと、受信側向けの問い合わせは破棄する。 */
    if (flow && (flow_control_is_well_formed(ctx->service.type, packet) == 0 ||
                 flow_control_payload_decode(packet, &flow_state, &flow_send_limit, &flow_reasons) != POTR_OK ||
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

    /* 未通知の基準と、知らされた番号の検査に使う次に割り当てる DATA の通番を、callback_mutex を取得する前に読む。 */
    is_shared = is_shared_destination_sender(ctx->service.type, ctx->role);
    next_seq = read_send_next_seq(ctx);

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
        if (!receiver->active && has_range_only(ctx, receiver) == 0 &&
            (oldest == NULL ||
             (monotonic_compare(receiver->retired_at, oldest->retired_at, &retired_order) == CPLAT_OK &&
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
        receiver->flow_silent = 0;

        /* 相手が 1 つの unicast では、相手が替わっても、サービスごとの時刻で届いたことを確かめる。 */
        (void)potr_internal_monotonic_atomic_time_store(&ctx->flow_last_packet_at, now);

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

        if (!is_shared && ctx->service.type == POTR_TYPE_UNICAST)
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

            /*
             * 上限なしを公開する前に、送信スレッドに管理表を調べさせる。
             * 管理表の更新が終わるまでは callback_mutex を保持している。
             */
            cplat_atomic_store_i32(&ctx->flow_request_pending, 1, CPLAT_MEMORY_ORDER_RELEASE);
            cplat_atomic_store_u64(&ctx->flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELEASE);
            cplat_local_lock_unlock(ctx->flow_limit_mutex);
        }

        if (report)
        {
            memcpy(receiver->path_state, packet->payload, POTR_MAX_PATH);
            receiver->last_report_at = now;
            receiver->active = 1;
            receiver->retired_at = (cplat_monotonic_time){0, 0};
            ctx->report_received = 1;

            /*
             * フロー制御パケットを失った場合に備え、受信報告の送出上限でも追い付く。
             * 保持している送出上限がある場合は、先へ進んでいる場合だけ更新する。
             */
            if (packet->seq_num != 0U)
            {
                uint64_t old_state = receiver->flow_send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK;

                if (is_new_receiver || old_state != POTR_FLOW_SEND_LIMIT_HELD)
                {
                    limit_applied = 1;
                }

                apply_reported_limit(ctx, receiver, packet->ack_num, now);
            }
        }
        else if (flow)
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
             */
            if ((flow_reasons & POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT) == 0U)
            {
                const potr_internal_receive_notice notice =
                    potr_internal_receive_notice_from_packet(packet, flow_reasons);

                apply_send_limit(ctx, receiver, flow_send_limit, now);
                limit_applied = 1;

                if (is_shared)
                {
                    confirmed_seq = receiver->delivery.confirmed_seq;
                    undelivered_peer_id = (potr_peer_id)receiver->session_id;
                    has_undelivered = potr_internal_delivery_accept_shared(&receiver->delivery, &notice, next_seq, now);
                }
                else
                {
                    confirmed_seq = ctx->delivery.confirmed_seq;
                    has_undelivered = potr_internal_delivery_accept_single(&ctx->delivery, &notice, next_seq, now,
                                                                           &undelivered_reason);
                }
            }
        }

        if (!is_shared && !limit_applied && ctx->service.type == POTR_TYPE_UNICAST)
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

    if (has_undelivered != 0)
    {
        potr_internal_report_undelivered(ctx, undelivered_peer_id, undelivered_reason, confirmed_seq, next_seq);
    }

    if (need_query != 0)
    {
        potr_internal_flow_control_send_query(ctx, NULL);
    }

    return ret;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_receiver_flow_suppressed(potr_context *ctx, cplat_monotonic_time now, uint32_t next_seq,
                                           size_t *tracked, potr_internal_optional_monotonic_time *until_out,
                                           uint32_t *allowance_out)
{
    potr_internal_receiver *receiver;
    size_t stopping_count = 0U;
    size_t tracked_count = 0U;
    size_t limit_reached_count = 0U;
    potr_internal_optional_monotonic_time earliest = potr_internal_optional_monotonic_time_none();
    const uint32_t initial_width = (ctx != NULL) ? flow_initial_width(ctx->service.type, ctx->global.window_size) : 0U;
    uint32_t min_allowance = UINT32_MAX;
    int suppressed = 0;

    if (ctx == NULL || tracked == NULL || until_out == NULL || allowance_out == NULL)
    {
        return 0;
    }

    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

    /*
     * 受信報告が途絶えた受信者を活動中の数から先に外す副作用だけを使い、到達できるグループの集合はここでは
     * 使わないため、戻り値は明示的に破棄する。
     */
    (void)potr_internal_receiver_groups_locked(ctx, now);

    if (type_uses_shared_destination(ctx->service.type))
    {
        int limit_stalled = 0;

        suppressed =
            shared_flow_suppressed_locked(ctx, now, next_seq, tracked, until_out, &limit_stalled, allowance_out);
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
            receiver->flow_send_limit =
                flow_send_limit_clamp_initial(receiver->flow_send_limit, next_seq, initial_width);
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

        limit_state = flow_send_limit_judge(receiver->flow_send_limit, initial_width, activity_at,
                                            &receiver->flow_limit_stalled_at, next_seq, now,
                                            ctx->flow_control_config.request_lifetime, &limit_until, &allowance);

        /* unicast で有効期限の間、相手から何も届かなかった場合は「相手なし」へ遷移する。 */
        if (limit_state == POTR_SEND_LIMIT_EXPIRED)
        {
            receiver->flow_send_limit = POTR_FLOW_SEND_LIMIT_NO_PEER;
            receiver->flow_silent = 1;
            potr_internal_optional_monotonic_time_clear(&receiver->flow_limit_stalled_at);
        }
        else if (limit_state == POTR_SEND_LIMIT_OPEN && allowance < min_allowance)
        {
            min_allowance = allowance;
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
    *allowance_out = min_allowance;

    return suppressed;
}

/* Doxygen コメントは、宣言に記載 */

size_t potr_internal_receiver_query_list(potr_context *ctx, cplat_monotonic_time now, uint32_t next_seq,
                                         potr_internal_packet_session_hdr *list, size_t capacity)
{
    uint32_t keys[POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX]; /* list と同じ順の、並べ替えの値。小さいほど前に置く。 */
    const potr_internal_receiver *receiver;
    size_t stalled_capacity;
    size_t count = 0U;
    size_t first;
    int has_unknown = 0;

    if (ctx == NULL || list == NULL || !is_shared_destination_sender(ctx->service.type, ctx->role))
    {
        return 0U;
    }

    if (capacity > (size_t)POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX)
    {
        capacity = (size_t)POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX;
    }

    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

    for (receiver = ctx->receivers; receiver != NULL && has_unknown == 0; receiver = receiver->next)
    {
        has_unknown = is_idle_unknown(receiver, now, next_seq);
    }

    /* 止めている受信者が多くても、手待ちの受信者がいるかを確かめられるように、1 個分を空ける。 */
    stalled_capacity = (has_unknown != 0 && capacity > 1U) ? capacity - 1U : capacity;

    /* 止めている受信者を、送出上限が手前のものから順に載せる。 */
    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        if (receiver->flow_excluded == 0 && is_at_send_limit(receiver, next_seq))
        {
            const uint32_t over = next_seq - (uint32_t)(receiver->flow_send_limit & 0xFFFFFFFFU);

            count = insert_query_target(list, keys, 0U, count, stalled_capacity, receiver, UINT32_MAX - over);
        }
    }

    first = count;

    /* 続けて、手待ちか分からない受信者を、知らせた番号が先にあるものから順に載せる。 */
    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        if (is_idle_unknown(receiver, now, next_seq))
        {
            const uint32_t key =
                (receiver->delivery.is_notified != 0) ? next_seq - receiver->delivery.confirmed_seq : UINT32_MAX;

            count = insert_query_target(list, keys, first, count, capacity, receiver, key);
        }
    }

    cplat_local_lock_unlock(ctx->callback_mutex);

    return count;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_receiver_requester_state(potr_context *ctx, const potr_internal_packet_session_hdr *requester,
                                           potr_internal_requester_state *state_out)
{
    const potr_internal_receiver *receiver;

    memset(state_out, 0, sizeof(*state_out));

    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
    receiver = find_receiver(ctx, requester);

    if (receiver != NULL)
    {
        state_out->reject_record = receiver->reject_record;
        state_out->delivery = receiver->delivery;
        state_out->is_excluded = receiver->flow_excluded;
    }

    if (!type_uses_shared_destination(ctx->service.type))
    {
        /* unicast では、相手が替わっても引き継ぐ番号を、サービスに 1 つだけ持つ。受信報告が届いていない相手でも使う。 */
        state_out->delivery = ctx->delivery;
    }

    cplat_local_lock_unlock(ctx->callback_mutex);

    return receiver != NULL;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_receiver_record_reject(potr_context *ctx, const potr_internal_packet_session_hdr *requester,
                                          uint32_t seq_num, potr_internal_nack_sent sent, cplat_monotonic_time sent_at)
{
    potr_internal_receiver *receiver;

    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
    receiver = find_receiver(ctx, requester);

    if (receiver != NULL)
    {
        potr_internal_response_record_set(&receiver->reject_record, seq_num, sent, sent_at);
    }

    cplat_local_lock_unlock(ctx->callback_mutex);
}

/* Doxygen コメントは、宣言に記載 */

size_t potr_internal_receiver_unconfirmed_list(potr_context *ctx, cplat_monotonic_time now, uint32_t next_seq,
                                               size_t *position, potr_internal_packet_session_hdr *list,
                                               size_t capacity)
{
    potr_internal_receiver *receiver;
    size_t index = 0U;
    size_t count = 0U;

    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

    for (receiver = ctx->receivers; receiver != NULL && count < capacity; receiver = receiver->next)
    {
        /* 問い合わせの合間に確認が進んでも、走査済みの項目の数は変わらない。 */
        if (index++ < *position)
        {
            continue;
        }

        if (is_close_target(receiver) == 0 || is_all_confirmed(receiver, next_seq) != 0)
        {
            continue;
        }

        if (!potr_internal_optional_monotonic_time_is_set(&receiver->delivery.close_query_at))
        {
            potr_internal_optional_monotonic_time_set(&receiver->delivery.close_query_at, now);
        }

        fill_session(receiver, &list[count]);
        count++;
    }

    *position = index;
    cplat_local_lock_unlock(ctx->callback_mutex);

    return count;
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_receiver_close_status
potr_internal_receiver_get_close_status(potr_context *ctx, cplat_monotonic_time now, uint32_t next_seq,
                                        potr_internal_optional_monotonic_time *until_out)
{
    potr_internal_receiver_close_status status = {0U, 0U, 0U};
    const potr_internal_receiver *receiver;

    potr_internal_optional_monotonic_time_clear(until_out);
    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

    /* 期限切れの受信者を活動中から外す副作用だけを使うため、戻り値は明示的に破棄する。 */
    (void)potr_internal_receiver_groups_locked(ctx, now);

    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        cplat_monotonic_time since;
        cplat_monotonic_time give_up_at;

        if (is_close_target(receiver) == 0)
        {
            continue;
        }

        status.found++;

        if (is_all_confirmed(receiver, next_seq) != 0)
        {
            continue;
        }

        status.unconfirmed++;

        if (receiver->flow_excluded != 0 || receiver->flow_silent != 0)
        {
            continue;
        }

        since = potr_internal_optional_monotonic_time_is_set(&receiver->delivery.close_query_at)
                    ? receiver->delivery.close_query_at.value
                    : now;
        if (monotonic_is_after(receiver->flow_last_packet_at, since))
        {
            since = receiver->flow_last_packet_at;
        }

        if (monotonic_add(since, ctx->flow_control_config.request_lifetime, &give_up_at) == CPLAT_OK &&
            monotonic_is_after(give_up_at, now))
        {
            status.waiting++;
            monotonic_keep_earliest(give_up_at, until_out);
        }
    }

    cplat_local_lock_unlock(ctx->callback_mutex);

    return status;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_receiver_is_silent(potr_context *ctx)
{
    const potr_internal_receiver *receiver;
    const potr_internal_receiver *latest = NULL;
    int is_silent = 0;

    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        if (latest == NULL || monotonic_is_after(receiver->flow_last_packet_at, latest->flow_last_packet_at))
        {
            latest = receiver;
        }
    }

    if (latest != NULL)
    {
        is_silent =
            latest->flow_silent != 0 && potr_internal_optional_monotonic_time_is_set(&latest->flow_first_limit_at);
    }

    cplat_local_lock_unlock(ctx->callback_mutex);

    return is_silent;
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

    if (type_uses_shared_destination(ctx->service.type))
    {
        /* いなくなった受信者の送出上限で、残りの受信者への送信を止めない。届いた番号は、次の通知から数え直す。 */
        receiver->flow_send_limit = 0U;
        potr_internal_optional_monotonic_time_clear(&receiver->flow_limit_stalled_at);
        receiver->delivery.is_notified = 0;
    }

    if (receiver->flow_excluded)
    {
        receiver->flow_excluded = 0;
        receiver->flow_stall_accum = cplat_timespan_zero();
        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "flow_control[service_id=%" PRId64 "]: receiver session=%u unexcluded (%s)",
                   ctx->service.service_id, (unsigned)receiver->session_id, reason);
    }
}

/*
 * multicast と broadcast の受信者で、範囲の通知だけが届き、受信報告がまだ届いていないかを返す。
 * 受信報告が失われたまま受信者がいなくなると、受信報告の期限では外せないため、期限の判定を分ける。
 * callback_mutex を保持して呼ぶ。
 */
static int has_range_only(const potr_context *ctx, const potr_internal_receiver *receiver)
{
    return type_uses_shared_destination(ctx->service.type) && !receiver->active &&
           (receiver->delivery.is_notified != 0 || receiver->flow_send_limit != 0U);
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

/* 受信者の送出上限に達しているかを返す。callback_mutex を保持して呼ぶ。 */
static int is_at_send_limit(const potr_internal_receiver *receiver, uint32_t next_seq)
{
    return receiver->flow_send_limit != 0U &&
           (int32_t)((uint32_t)(receiver->flow_send_limit & 0xFFFFFFFFU) - next_seq) <= 0;
}

/*
 * 待つ対象の受信者が手待ちか (送ったデータをすべて受け取り、処理も終えているか) を返す。
 * 知らせを受けていない受信者は、手待ちとしない。callback_mutex を保持して呼ぶ。
 */
static int is_idle_receiver(const potr_internal_receiver *receiver, cplat_monotonic_time now, uint32_t next_seq)
{
    return receiver->active != 0 && receiver->flow_excluded == 0 && receiver->delivery.is_notified != 0 &&
           receiver->delivery.has_pending == 0 && receiver->delivery.confirmed_seq == next_seq &&
           !optional_monotonic_is_after(receiver->flow_request_expires_at, now);
}

/*
 * 送信を止めていない、待つ対象の受信者で、手待ちかどうかを問い合わせる必要があるかを返す。
 * callback_mutex を保持して呼ぶ。
 */
static int is_idle_unknown(const potr_internal_receiver *receiver, cplat_monotonic_time now, uint32_t next_seq)
{
    return receiver->active != 0 && receiver->flow_excluded == 0 && !is_at_send_limit(receiver, next_seq) &&
           !optional_monotonic_is_after(receiver->flow_request_expires_at, now) &&
           !is_idle_receiver(receiver, now, next_seq);
}

/*
 * 問い合わせの宛先の並びの first 番目以降へ、key の小さい順になるように受信者を加え、加えた後の数を返す。
 * key が同じなら先に加えたものを前に置き、capacity に入りきらない分は後ろから捨てる。
 */
static size_t insert_query_target(potr_internal_packet_session_hdr *list, uint32_t *keys, size_t first, size_t count,
                                  size_t capacity, const potr_internal_receiver *receiver, uint32_t key)
{
    size_t position = count;

    while (position > first && key < keys[position - 1U])
    {
        position--;
    }

    if (position >= capacity)
    {
        return count;
    }

    if (count < capacity)
    {
        count++;
    }

    memmove(&list[position + 1U], &list[position], (count - position - 1U) * sizeof(list[0]));
    memmove(&keys[position + 1U], &keys[position], (count - position - 1U) * sizeof(keys[0]));
    fill_session(receiver, &list[position]);
    keys[position] = key;

    return count;
}

/* 受信者の送出上限を上書きする。callback_mutex を保持して呼ぶ。 */
static void apply_send_limit(potr_context *ctx, potr_internal_receiver *receiver, uint32_t send_limit,
                             cplat_monotonic_time now)
{
    if ((receiver->flow_send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK) != POTR_FLOW_SEND_LIMIT_HELD)
    {
        potr_internal_optional_monotonic_time_set(&receiver->flow_first_limit_at, now);
        potr_internal_optional_monotonic_time_clear(&receiver->flow_limit_stalled_at);
    }

    receiver->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | (uint64_t)send_limit;
    receiver->flow_limit_received_at = now;
    cplat_atomic_store_i32(&ctx->flow_request_pending, 1, CPLAT_MEMORY_ORDER_RELEASE);
}

/*
 * 受信報告に載った送出上限を反映する。フロー制御パケットより古い値のことがあるため、保持中は先へ進んでいる場合だけ更新する。
 * callback_mutex を保持して呼ぶ。
 */
static void apply_reported_limit(potr_context *ctx, potr_internal_receiver *receiver, uint32_t send_limit,
                                 cplat_monotonic_time now)
{
    const uint32_t held = (uint32_t)(receiver->flow_send_limit & 0xFFFFFFFFU);

    if ((receiver->flow_send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK) != POTR_FLOW_SEND_LIMIT_HELD ||
        (int32_t)(send_limit - held) > 0)
    {
        apply_send_limit(ctx, receiver, send_limit, now);
    }
}

/* 識別子が一致する受信者を返す。ない場合は NULL を返す。callback_mutex を保持して呼ぶ。 */
static potr_internal_receiver *find_receiver(const potr_context *ctx, const potr_internal_packet_session_hdr *session)
{
    potr_internal_receiver *receiver = ctx->receivers;

    while (receiver != NULL &&
           (receiver->session_id != session->session_id || receiver->session_tv_sec != session->session_tv_sec ||
            receiver->session_tv_nsec != session->session_tv_nsec))
    {
        receiver = receiver->next;
    }

    return receiver;
}

/* サービスを閉じるときに確かめる受信者かを返す。callback_mutex を保持して呼ぶ。 */
static int is_close_target(const potr_internal_receiver *receiver)
{
    return receiver->active != 0 || receiver->delivery.is_notified != 0;
}

/* 最後まで届いたことを確かめた受信者かを返す。callback_mutex を保持して呼ぶ。 */
static int is_all_confirmed(const potr_internal_receiver *receiver, uint32_t next_seq)
{
    return receiver->delivery.is_notified != 0 && receiver->delivery.confirmed_seq == next_seq;
}

/* 受信者のセッション識別子を、問い合わせに載せる形で取り出す。 */
static void fill_session(const potr_internal_receiver *receiver, potr_internal_packet_session_hdr *session)
{
    memset(session, 0, sizeof(*session));
    session->session_id = receiver->session_id;
    session->session_tv_sec = receiver->session_tv_sec;
    session->session_tv_nsec = receiver->session_tv_nsec;
}

/*
 * 除外している受信者の現在の状態を、積算の判定で使う区分へ分ける。活動中でない場合は、止める状態として扱わない。
 * callback_mutex を保持して呼ぶ。
 */
static potr_internal_flow_stall_kind excluded_receiver_stall_kind(const potr_internal_receiver *receiver,
                                                                  cplat_monotonic_time now, uint32_t next_seq)
{
    if (!receiver->active)
    {
        return POTR_FLOW_STALL_NONE;
    }

    return receiver_stall_kind(receiver, now, is_at_send_limit(receiver, next_seq));
}

/*
 * multicast と broadcast の受信者 1 件について、保持中の送出上限を判定し、期限切れなら破棄する。
 * 同じ (now, next_seq) に対してべき等である。callback_mutex を保持して呼ぶ。
 */
static potr_internal_send_limit_state
judge_shared_receiver_limit(const potr_context *ctx, potr_internal_receiver *receiver, cplat_monotonic_time now,
                            uint32_t next_seq, cplat_monotonic_time *limit_until, uint32_t *allowance)
{
    cplat_monotonic_time activity_at;
    potr_internal_send_limit_state limit_state;

    *allowance = UINT32_MAX;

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
        flow_send_limit_judge(receiver->flow_send_limit, flow_initial_width(ctx->service.type, ctx->global.window_size),
                              potr_internal_optional_monotonic_time_some(activity_at), &receiver->flow_limit_stalled_at,
                              next_seq, now, ctx->flow_control_config.request_lifetime, limit_until, allowance);

    if (limit_state == POTR_SEND_LIMIT_EXPIRED)
    {
        receiver->flow_send_limit = 0U;
        receiver->flow_silent = 1;
        potr_internal_optional_monotonic_time_clear(&receiver->flow_limit_stalled_at);
    }

    return limit_state;
}

/* multicast と broadcast で、手待ちの受信者の数を返す。callback_mutex を保持して呼ぶ。 */
static size_t idle_receiver_count(const potr_context *ctx, cplat_monotonic_time now, uint32_t next_seq)
{
    const potr_internal_receiver *receiver;
    size_t count = 0U;

    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        if (is_idle_receiver(receiver, now, next_seq))
        {
            count++;
        }
    }

    return count;
}

/*
 * multicast と broadcast の送信者について、積算、除外、除外の解除、および止める判定を行う。
 * callback_mutex を保持して呼ぶ。
 */
static int shared_flow_suppressed_locked(potr_context *ctx, cplat_monotonic_time now, uint32_t next_seq,
                                         size_t *tracked, potr_internal_optional_monotonic_time *until,
                                         int *limit_stalled, uint32_t *allowance_out)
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
    uint32_t min_allowance = UINT32_MAX;
    size_t idle_count;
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
     * サービスを閉じる間も同じ判定を行い、スレッド終了・致命的エラーでは待機から抜ける。
     */
    if (ctx->flow_judge_has_last != 0)
    {
        if (cplat_monotonic_time_difference(&now, &ctx->flow_judge_last_at, &elapsed) != CPLAT_OK)
        {
            elapsed = cplat_timespan_zero();
        }

        prev_stalled = ctx->flow_judge_last_suppressed;
    }

    /* 積算を変える前に前回と今回の停止数を求める。 */
    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        cplat_monotonic_time limit_until = {0, 0};
        uint32_t allowance = 0U;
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
                                        judge_shared_receiver_limit(ctx, receiver, now, next_seq, &limit_until,
                                                                    &allowance) == POTR_SEND_LIMIT_REACHED);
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

    /*
     * 第 1 走査: 除外の解除と、直前の区間の積算。
     * 全体が遅い区間と、手待ちの受信者がいなかった区間は、1 個の受信者のための停止ではないため減算する。
     */
    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        if (receiver->flow_excluded)
        {
            int inactive = !receiver->active;
            int ahead = receiver->flow_send_limit != 0U &&
                        (int32_t)((uint32_t)(receiver->flow_send_limit & 0xFFFFFFFFU) - next_seq) > 0;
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
                receiver->flow_unexclude_pending = 0;
                receiver->flow_unexclude_since_at = (cplat_monotonic_time){0, 0};
                const char *reason = "send limit recovered";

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
        if (receiver->flow_last_stall != POTR_FLOW_STALL_HELD)
        {
            receiver->flow_stall_accum =
                flow_stall_accum_update(receiver->flow_stall_accum, elapsed,
                                        !previous_all_slow && prev_stalled && receiver->flow_last_other_idle != 0 &&
                                            receiver->flow_last_stall == POTR_FLOW_STALL_COUNTED);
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
            uint32_t allowance = 0U;

            if (receiver->flow_excluded ||
                cplat_timespan_compare(&receiver->flow_stall_accum, &grace, &grace_compare) != CPLAT_OK ||
                grace_compare < 0)
            {
                continue;
            }

            /* 止める状態でない受信者と、通信記録だけを理由とする要求で止まっている受信者は、除外しない。 */
            if (receiver_stall_kind(receiver, now,
                                    judge_shared_receiver_limit(ctx, receiver, now, next_seq, &limit_until,
                                                                &allowance) == POTR_SEND_LIMIT_REACHED) !=
                POTR_FLOW_STALL_COUNTED)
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
        victim->flow_unexclude_pending = 0;
        victim->flow_unexclude_since_at = (cplat_monotonic_time){0, 0};
        excluded_count++;

        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "flow_control[service_id=%" PRId64 "]: receiver session=%u excluded",
                   ctx->service.service_id, (unsigned)victim->session_id);
    }

    idle_count = idle_receiver_count(ctx, now, next_seq);

    /* 第 3 走査: 積算の上限の丸め、止める状態の集計、追跡対象の集計、および次の判定時刻の算出。 */
    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        cplat_monotonic_time limit_until = {0, 0};
        uint32_t allowance = 0U;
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
        }

        limit_state = judge_shared_receiver_limit(ctx, receiver, now, next_seq, &limit_until, &allowance);
        valid = optional_monotonic_is_after(receiver->flow_request_expires_at, now);
        stopping = valid || limit_state == POTR_SEND_LIMIT_REACHED;
        receiver->flow_last_stall = receiver_stall_kind(receiver, now, limit_state == POTR_SEND_LIMIT_REACHED);
        receiver->flow_last_other_idle = (idle_count > (is_idle_receiver(receiver, now, next_seq) ? 1U : 0U)) ? 1 : 0;

        if (limit_state == POTR_SEND_LIMIT_REACHED)
        {
            limit_reached_count++;
        }
        else if (allowance < min_allowance)
        {
            min_allowance = allowance;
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
            if (!current_all_slow && excluded_count < excluded_limit && receiver->flow_last_other_idle != 0 &&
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
    *allowance_out = min_allowance;

    return (stopping_count != 0U) ? 1 : 0;
}
