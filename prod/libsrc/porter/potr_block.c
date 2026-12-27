/**
 *******************************************************************************
 *  @file           potr_block.c
 *  @brief          閉塞の記録と照合を実装します。
 *  @author         Tetsuo Honda
 *  @date           2026/12/26
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <cplat/base/platform.h>
#include <cplat/clock/timespan.h>
#include <cplat/crt/stdlib.h>
#include <cplat/crt/string.h>
#include <cplat/net/endpoint.h>
#include <cplat/sync/atomic.h>
#include <cplat/sync/sync.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/potr_block.h>
#include <porter/potr_context.h>
#include <porter/potr_peer_table.h>
#include <porter/potr_type_properties.h>
#include <porter/protocol/config_member.h>

/* 記録と照らし合わせる相手。端局を指さない場合は、アドレスをすべて 0 とする。 */
typedef struct block_subject
{
    uint32_t member_id;
    uint32_t address;                     /* 経路が分からないアドレス (NBO)。なければ 0 */
    uint32_t path_address[POTR_MAX_PATH]; /* 経路ごとのアドレス (NBO)。不明な経路は 0 */
    uint32_t session_id;
    int session_known;
    int _pad[2];
    cplat_utc_time session_ts;
} block_subject;

static int resolve_member(const potr_context *ctx, const potr_block_peer *peer, potr_internal_block_target *target_out);
static const potr_internal_group_member *find_member(const potr_context *ctx, uint32_t member_id);
static int is_address_in_member(const potr_internal_group_member *member, uint32_t address);
static block_subject subject_of_target(const potr_context *ctx, const potr_internal_block_target *target);
static void copy_peer_identity(block_subject *subject, const potr_internal_peer_context *peer);
static int peer_has_address(const potr_internal_peer_context *peer, uint32_t address);
static int record_has_address(const potr_internal_block_record *record, uint32_t address);
static int record_has_session(const potr_internal_block_record *record, const block_subject *subject);
static int record_is_station(const potr_internal_block_record *record, const block_subject *subject);
static potr_internal_block_record *find_record_locked(const potr_context *ctx, const block_subject *subject,
                                                      int path_index, int is_station);
static void merge_subject(potr_internal_block_record *record, const block_subject *subject);
static void merge_missing_addresses(potr_internal_block_record *record, const potr_internal_block_record *other);
static void remove_record_locked(potr_context *ctx, potr_internal_block_record *record);
static void update_summary_locked(potr_context *ctx);
static uint32_t own_path_bits(const potr_context *ctx);
static uint32_t path_bits(int path_index);
static uint32_t collect_paths(potr_context *ctx, const block_subject *subject);
static int is_member_destination(const potr_context *ctx, uint32_t member_id, int path_idx, uint32_t address);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_block_init(potr_context *ctx)
{
    if (cplat_local_lock_create(&ctx->block.operation_mutex) != CPLAT_OK ||
        cplat_local_lock_create(&ctx->block.mutex) != CPLAT_OK)
    {
        return POTR_ERR_UNKNOWN;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_block_dispose(potr_context *ctx)
{
    while (ctx->block.first != NULL)
    {
        potr_internal_block_record *record = ctx->block.first;

        ctx->block.first = record->next;
        cplat_free(record);
    }

    ctx->block.last = NULL;
    ctx->block.count = 0U;

    if (ctx->block.mutex != NULL)
    {
        cplat_local_lock_dispose(ctx->block.mutex);
        ctx->block.mutex = NULL;
    }

    if (ctx->block.operation_mutex != NULL)
    {
        cplat_local_lock_dispose(ctx->block.operation_mutex);
        ctx->block.operation_mutex = NULL;
    }
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_block_resolve(const potr_context *ctx, const potr_block_peer *peer, size_t path_index,
                                potr_internal_block_target *target_out)
{
    memset(target_out, 0, sizeof(*target_out));
    target_out->path_index = POTR_INTERNAL_BLOCK_ALL_PATHS;

    if (ctx->service.type == POTR_TYPE_TCP_BIDIR || is_bidirectional_udp_type(ctx->service.type) ||
        (peer != NULL && !is_group_type(ctx->service.type)))
    {
        return POTR_ERR_UNSUPPORTED;
    }

    if (path_index != POTR_BLOCK_ALL_PATHS)
    {
        if (path_index >= (size_t)ctx->n_path)
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }

        target_out->path_index = (int)path_index;
    }

    if (peer == NULL)
    {
        return POTR_OK;
    }

    return resolve_member(ctx, peer, target_out);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_block_add(potr_context *ctx, const potr_internal_block_target *target)
{
    const block_subject subject = subject_of_target(ctx, target);
    potr_internal_block_record *record;
    potr_internal_block_record *created = NULL;

    cplat_local_lock_lock(ctx->block.mutex, cplat_timespan_infinity());
    record = find_record_locked(ctx, &subject, target->path_index, target->address != 0U);

    if (record == NULL)
    {
        created = (potr_internal_block_record *)cplat_calloc(1U, sizeof(*created));
        if (created == NULL)
        {
            cplat_local_lock_unlock(ctx->block.mutex);
            return POTR_ERR_OUT_OF_MEMORY;
        }

        created->member_id = subject.member_id;
        created->path_index = target->path_index;
        created->address = target->address;

        if (target->address_text != NULL)
        {
            /* 解析に成功したアドレスは POTR_ADDR_SIZE に収まるため、戻り値は明示的に破棄する。 */
            (void)cplat_strcpy(created->address_text, sizeof(created->address_text), target->address_text);
        }

        if (ctx->block.last != NULL)
        {
            ctx->block.last->next = created;
        }
        else
        {
            ctx->block.first = created;
        }

        ctx->block.last = created;
        ctx->block.count++;
        record = created;
    }

    if (target->address != 0U)
    {
        merge_subject(record, &subject);
    }

    update_summary_locked(ctx);
    cplat_local_lock_unlock(ctx->block.mutex);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_block_remove(potr_context *ctx, const potr_internal_block_target *target)
{
    const block_subject subject = subject_of_target(ctx, target);
    potr_internal_block_record *record;
    int result = POTR_ERR_NOT_FOUND;

    cplat_local_lock_lock(ctx->block.mutex, cplat_timespan_infinity());
    record = find_record_locked(ctx, &subject, target->path_index, target->address != 0U);

    if (record != NULL)
    {
        remove_record_locked(ctx, record);
        update_summary_locked(ctx);
        result = POTR_OK;
    }

    cplat_local_lock_unlock(ctx->block.mutex);

    return result;
}

/* Doxygen コメントは、宣言に記載 */

size_t potr_internal_block_list(potr_context *ctx, potr_block_info *items, size_t capacity)
{
    const potr_internal_block_record *record;
    size_t total = 0U;

    cplat_local_lock_lock(ctx->block.mutex, cplat_timespan_infinity());

    for (record = ctx->block.first; record != NULL; record = record->next)
    {
        if (total < capacity)
        {
            memset(&items[total], 0, sizeof(items[total]));
            items[total].member_id = record->member_id;
            items[total].path_index = POTR_BLOCK_ALL_PATHS;

            if (record->path_index != POTR_INTERNAL_BLOCK_ALL_PATHS)
            {
                items[total].path_index = (size_t)record->path_index;
            }

            memcpy(items[total].address, record->address_text, sizeof(items[total].address));
        }

        total++;
    }

    cplat_local_lock_unlock(ctx->block.mutex);

    return total;
}

/* Doxygen コメントは、宣言に記載 */

uint32_t potr_internal_block_service_paths(const potr_context *ctx)
{
    return cplat_atomic_load_u32(&ctx->block.service_paths, CPLAT_MEMORY_ORDER_ACQUIRE);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_block_is_service_blocked(const potr_context *ctx)
{
    const uint32_t blocked = potr_internal_block_service_paths(ctx);
    const uint32_t own_paths = own_path_bits(ctx);

    return blocked != 0U && (blocked & own_paths) == own_paths;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_block_add_pending(potr_context *ctx, uint32_t paths)
{
    uint32_t current = cplat_atomic_load_u32(&ctx->block.pending_paths, CPLAT_MEMORY_ORDER_ACQUIRE);

    while (!cplat_atomic_compare_exchange_u32(&ctx->block.pending_paths, &current, current | paths,
                                              CPLAT_MEMORY_ORDER_ACQ_REL))
    {
        /* ほかのスレッドが変えた場合は、読み直した値に加える。 */
    }
}

/* Doxygen コメントは、宣言に記載 */

uint32_t potr_internal_block_take_pending(potr_context *ctx, uint32_t paths)
{
    uint32_t current = cplat_atomic_load_u32(&ctx->block.pending_paths, CPLAT_MEMORY_ORDER_ACQUIRE);

    while ((current & paths) != 0U && !cplat_atomic_compare_exchange_u32(&ctx->block.pending_paths, &current,
                                                                         current & ~paths, CPLAT_MEMORY_ORDER_ACQ_REL))
    {
        /* ほかのスレッドが変えた場合は、読み直した値から取り出す。 */
    }

    return current & paths;
}

/* Doxygen コメントは、宣言に記載 */

uint32_t potr_internal_block_peer_paths(potr_context *ctx, const potr_internal_peer_context *peer)
{
    block_subject subject;

    memset(&subject, 0, sizeof(subject));
    subject.member_id = peer->member_id;

    if (peer->is_fixed == 0)
    {
        copy_peer_identity(&subject, peer);
    }

    return collect_paths(ctx, &subject);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_block_is_peer_blocked(const potr_context *ctx, const potr_internal_peer_context *peer)
{
    const uint32_t own_paths = own_path_bits(ctx);
    uint32_t known_paths = 0U;
    int i;

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        if (!endpoint_is_unset(&peer->dest_addr[i]))
        {
            known_paths |= own_paths & (1U << i);
        }
    }

    return known_paths != 0U && (peer->blocked_paths & known_paths) == known_paths;
}

/* Doxygen コメントは、宣言に記載 */

uint32_t potr_internal_block_station_paths(potr_context *ctx, uint32_t member_id, uint32_t address)
{
    block_subject subject;

    memset(&subject, 0, sizeof(subject));
    subject.member_id = member_id;
    subject.address = address;

    return collect_paths(ctx, &subject);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_block_rejects_packet(potr_context *ctx, const potr_packet *packet, int path_idx, uint32_t address,
                                       int has_peer)
{
    /* 証明書方式の鍵はピアが持つため、ピアがなければ認証できない。 */
    const int can_learn_address = has_peer != 0 || ctx->service.auth != POTR_AUTH_CERT;
    const potr_internal_block_record *record;
    block_subject subject;
    int is_rejected = 0;
    int is_learnable = 0;

    if (cplat_atomic_load_i32(&ctx->block.active, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        return 0;
    }

    memset(&subject, 0, sizeof(subject));
    subject.member_id = packet->member_id;
    subject.session_known = 1;
    subject.session_id = packet->session_id;
    session_ts_from_hdr(packet->session_tv_sec, packet->session_tv_nsec, &subject.session_ts);

    cplat_local_lock_lock(ctx->block.mutex, cplat_timespan_infinity());

    for (record = ctx->block.first; record != NULL; record = record->next)
    {
        const int is_covered = (path_bits(record->path_index) & (1U << path_idx)) != 0U;

        if (record->address == 0U)
        {
            if (is_covered != 0 && (record->member_id == 0U || record->member_id == packet->member_id))
            {
                /* 端局によらない閉塞では、端局の記録に加える情報があっても、認証の前に破棄する。 */
                is_rejected = 1;
                is_learnable = 0;
                break;
            }
        }
        else if (record->member_id == packet->member_id)
        {
            const int has_address = record_has_address(record, address);
            const int has_session = record_has_session(record, &subject);

            if (is_covered != 0 && (has_address != 0 || has_session != 0))
            {
                is_rejected = 1;
            }

            if ((has_address != 0 && has_session == 0 && has_peer != 0) ||
                (has_address == 0 && has_session != 0 && can_learn_address != 0))
            {
                is_learnable = 1;
            }
        }
    }

    cplat_local_lock_unlock(ctx->block.mutex);

    return is_rejected != 0 && is_learnable == 0;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_block_learn(potr_context *ctx, const potr_internal_peer_context *peer, uint32_t member_id,
                               int path_idx, uint32_t address, uint32_t session_id, const cplat_utc_time *session_ts)
{
    block_subject subject;
    potr_internal_block_record *record;
    potr_internal_block_record *next;

    if (cplat_atomic_load_i32(&ctx->block.active, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        return;
    }

    memset(&subject, 0, sizeof(subject));
    subject.member_id = member_id;

    if (peer != NULL)
    {
        copy_peer_identity(&subject, peer);
    }

    subject.path_address[path_idx] = address;
    subject.session_known = 1;
    subject.session_id = session_id;
    subject.session_ts = *session_ts;

    cplat_local_lock_lock(ctx->block.mutex, cplat_timespan_infinity());

    for (record = ctx->block.first; record != NULL; record = next)
    {
        potr_internal_block_record *first;

        next = record->next;

        if (!record_is_station(record, &subject))
        {
            continue;
        }

        first = find_record_locked(ctx, &subject, record->path_index, 1);

        if (first != NULL && first != record)
        {
            /* 先に閉塞した記録へは、すでに subject を加えている。残りは、外す記録だけが持つ経路のアドレスである。 */
            merge_missing_addresses(first, record);
            remove_record_locked(ctx, record);
            continue;
        }

        merge_subject(record, &subject);
    }

    update_summary_locked(ctx);
    cplat_local_lock_unlock(ctx->block.mutex);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_block_is_destination_blocked(potr_context *ctx, int path_idx, const cplat_ipv4_endpoint *endpoint)
{
    const potr_internal_block_record *record;
    int is_blocked = 0;

    if ((potr_internal_block_service_paths(ctx) & (1U << path_idx)) != 0U)
    {
        return 1;
    }

    if (cplat_atomic_load_i32(&ctx->block.active, CPLAT_MEMORY_ORDER_ACQUIRE) == 0 || !is_group_type(ctx->service.type))
    {
        return 0;
    }

    cplat_local_lock_lock(ctx->block.mutex, cplat_timespan_infinity());

    for (record = ctx->block.first; record != NULL && is_blocked == 0; record = record->next)
    {
        if (record->member_id == 0U || (path_bits(record->path_index) & (1U << path_idx)) == 0U)
        {
            continue;
        }

        if (record->address != 0U)
        {
            is_blocked = record_has_address(record, endpoint->address);
        }
        else
        {
            is_blocked = is_member_destination(ctx, record->member_id, path_idx, endpoint->address);
        }
    }

    cplat_local_lock_unlock(ctx->block.mutex);

    return is_blocked;
}

/* 相手の指定を名簿と照合する。戻り値は potr_internal_block_resolve() と同じである。 */
static int resolve_member(const potr_context *ctx, const potr_block_peer *peer, potr_internal_block_target *target_out)
{
    const potr_internal_group_member *member = find_member(ctx, peer->member_id);

    if (member == NULL || peer->member_id == ctx->self_member_id)
    {
        return POTR_ERR_NOT_FOUND;
    }

    target_out->member = member;

    if (peer->address == NULL)
    {
        return POTR_OK;
    }

    if (member->is_range == 0 || cplat_ipv4_parse(peer->address, &target_out->address) != CPLAT_OK ||
        target_out->address == 0U || !is_address_in_member(member, target_out->address))
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    target_out->address_text = peer->address;

    return POTR_OK;
}

/* 名簿からメンバー ID の要素を返す。なければ NULL を返す。 */
static const potr_internal_group_member *find_member(const potr_context *ctx, uint32_t member_id)
{
    size_t m;

    for (m = 0U; m < ctx->group_member_count; m++)
    {
        if (ctx->group_members[m].member_id == member_id)
        {
            return &ctx->group_members[m];
        }
    }

    return NULL;
}

/* アドレスが、メンバーのいずれかの経路のアドレスまたは範囲に含まれるかを返す。 */
static int is_address_in_member(const potr_internal_group_member *member, uint32_t address)
{
    int i;

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        if (member->path_present[i] != 0U && potr_internal_ipv4_range_contains(&member->path_range[i], address) != 0)
        {
            return 1;
        }
    }

    return 0;
}

/* 対象の相手を、記録と照らし合わせる形にする。接続中の端局の場合は、その端局のアドレスとセッションも含める。 */
static block_subject subject_of_target(const potr_context *ctx, const potr_internal_block_target *target)
{
    block_subject subject;
    int i;

    memset(&subject, 0, sizeof(subject));

    if (target->member == NULL)
    {
        return subject;
    }

    subject.member_id = target->member->member_id;
    subject.address = target->address;

    if (target->address == 0U || ctx->peers == NULL)
    {
        return subject;
    }

    for (i = 0; i < ctx->max_peers; i++)
    {
        const potr_internal_peer_context *peer = &ctx->peers[i];

        if (peer->active != 0 && peer->is_fixed == 0 && peer->member_id == subject.member_id &&
            peer_has_address(peer, target->address))
        {
            copy_peer_identity(&subject, peer);
            break;
        }
    }

    return subject;
}

/* 範囲の端局のピアが持つ経路ごとのアドレスとセッションを写す。 */
static void copy_peer_identity(block_subject *subject, const potr_internal_peer_context *peer)
{
    int i;

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        subject->path_address[i] = peer->dest_addr[i].address;
    }

    subject->session_known = peer->peer_session_known;
    subject->session_id = peer->peer_session_id;
    subject->session_ts = peer->peer_session_ts;
}

static int peer_has_address(const potr_internal_peer_context *peer, uint32_t address)
{
    int i;

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        if (!endpoint_is_unset(&peer->dest_addr[i]) && peer->dest_addr[i].address == address)
        {
            return 1;
        }
    }

    return 0;
}

/* 端局の記録に、アドレスが含まれるかを返す。0 は不明なアドレスのため、含まれないものとする。 */
static int record_has_address(const potr_internal_block_record *record, uint32_t address)
{
    int i;

    if (address == 0U)
    {
        return 0;
    }

    if (record->address == address)
    {
        return 1;
    }

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        if (record->path_address[i] == address)
        {
            return 1;
        }
    }

    return 0;
}

static int record_has_session(const potr_internal_block_record *record, const block_subject *subject)
{
    return record->session_known != 0 && subject->session_known != 0 && record->session_id == subject->session_id &&
           session_ts_compare(&record->session_ts, &subject->session_ts) == 0;
}

/* 端局の記録が subject の端局を指すかを返す。端局を指さない記録では 0 を返す。 */
static int record_is_station(const potr_internal_block_record *record, const block_subject *subject)
{
    int i;

    if (record->address == 0U || record->member_id != subject->member_id)
    {
        return 0;
    }

    if (record_has_address(record, subject->address) || record_has_session(record, subject))
    {
        return 1;
    }

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        if (record_has_address(record, subject->path_address[i]))
        {
            return 1;
        }
    }

    return 0;
}

/*
 * 同じ単位の記録のうち、最も先に閉塞したものを返す。なければ NULL を返す。
 * is_station が 1 の場合は subject の端局の記録を、0 の場合は端局を指さない記録を探す。呼び出し元は block.mutex を保持する。
 */
static potr_internal_block_record *find_record_locked(const potr_context *ctx, const block_subject *subject,
                                                      int path_index, int is_station)
{
    potr_internal_block_record *record;

    for (record = ctx->block.first; record != NULL; record = record->next)
    {
        if (record->path_index != path_index)
        {
            continue;
        }

        if (is_station != 0)
        {
            if (record_is_station(record, subject))
            {
                return record;
            }
        }
        else if (record->address == 0U && record->member_id == subject->member_id)
        {
            return record;
        }
    }

    return NULL;
}

/* 同じ端局と分かったアドレスとセッションを、端局の記録に加える。 */
static void merge_subject(potr_internal_block_record *record, const block_subject *subject)
{
    int i;

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        if (subject->path_address[i] != 0U)
        {
            record->path_address[i] = subject->path_address[i];
        }
    }

    if (subject->session_known != 0)
    {
        record->session_known = 1;
        record->session_id = subject->session_id;
        record->session_ts = subject->session_ts;
    }
}

/* 同じ端局の別の記録 other から、record にない経路のアドレスを加える。 */
static void merge_missing_addresses(potr_internal_block_record *record, const potr_internal_block_record *other)
{
    int i;

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        if (record->path_address[i] == 0U)
        {
            record->path_address[i] = other->path_address[i];
        }
    }
}

/* 記録を一覧から外して解放する。呼び出し元は block.mutex を保持する。 */
static void remove_record_locked(potr_context *ctx, potr_internal_block_record *record)
{
    potr_internal_block_record *previous = NULL;
    potr_internal_block_record *current = ctx->block.first;

    while (current != NULL && current != record)
    {
        previous = current;
        current = current->next;
    }

    if (current == NULL)
    {
        return;
    }

    if (previous != NULL)
    {
        previous->next = record->next;
    }
    else
    {
        ctx->block.first = record->next;
    }

    if (ctx->block.last == record)
    {
        ctx->block.last = previous;
    }

    ctx->block.count--;
    cplat_free(record);
}

/* ロックを取得せずに読む値を、記録に合わせて更新する。呼び出し元は block.mutex を保持する。 */
static void update_summary_locked(potr_context *ctx)
{
    const potr_internal_block_record *record;
    uint32_t service_paths = 0U;

    for (record = ctx->block.first; record != NULL; record = record->next)
    {
        if (record->member_id == 0U)
        {
            service_paths |= path_bits(record->path_index);
        }
    }

    cplat_atomic_store_u32(&ctx->block.service_paths, service_paths, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_i32(&ctx->block.active, ctx->block.count != 0U, CPLAT_MEMORY_ORDER_RELEASE);
}

/* 自局が通信に使う経路のビットを返す。GROUP では、名簿の自局の要素にある経路だけを数える。 */
static uint32_t own_path_bits(const potr_context *ctx)
{
    uint32_t paths = 0U;
    int i;

    for (i = 0; i < ctx->n_path; i++)
    {
        if (!is_group_type(ctx->service.type) || ctx->group_path_enabled[i] != 0U)
        {
            paths |= 1U << i;
        }
    }

    return paths;
}

/* 記録の経路番号を、対象の経路のビットにする。 */
static uint32_t path_bits(int path_index)
{
    if (path_index == POTR_INTERNAL_BLOCK_ALL_PATHS)
    {
        return POTR_INTERNAL_BLOCK_PATH_MASK;
    }

    return 1U << path_index;
}

/* subject の相手に当てはまる記録をすべて調べ、閉塞している経路のビットを返す。 */
static uint32_t collect_paths(potr_context *ctx, const block_subject *subject)
{
    const potr_internal_block_record *record;
    uint32_t paths = 0U;

    if (cplat_atomic_load_i32(&ctx->block.active, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        return 0U;
    }

    cplat_local_lock_lock(ctx->block.mutex, cplat_timespan_infinity());

    for (record = ctx->block.first; record != NULL; record = record->next)
    {
        if (record->member_id == 0U || (record->address == 0U && record->member_id == subject->member_id) ||
            record_is_station(record, subject))
        {
            paths |= path_bits(record->path_index);
        }
    }

    cplat_local_lock_unlock(ctx->block.mutex);

    return paths;
}

/*
 * 経路の宛先アドレスが、メンバーのものかを返す。
 * 範囲の中に固定の相手のアドレスがある場合は、固定の相手のものとし、範囲のメンバーのものとしない。
 */
static int is_member_destination(const potr_context *ctx, uint32_t member_id, int path_idx, uint32_t address)
{
    const potr_internal_group_member *member = find_member(ctx, member_id);
    size_t m;

    if (member == NULL || member->path_present[path_idx] == 0U ||
        potr_internal_ipv4_range_contains(&member->path_range[path_idx], address) == 0)
    {
        return 0;
    }

    for (m = 0U; m < ctx->group_member_count && member->is_range != 0; m++)
    {
        const potr_internal_group_member *other = &ctx->group_members[m];

        if (other->is_range == 0 && other->path_present[path_idx] != 0U &&
            potr_internal_ipv4_range_contains(&other->path_range[path_idx], address) != 0)
        {
            return 0;
        }
    }

    return 1;
}
