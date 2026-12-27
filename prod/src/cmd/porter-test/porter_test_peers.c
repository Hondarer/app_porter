/**
 *******************************************************************************
 *  @file           porter_test_peers.c
 *  @brief          porter-test が参加者の役割で認識した相手の一覧を実装します。
 *  @author         Tetsuo Honda
 *  @date           2026/12/27
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *******************************************************************************
 */

#include "porter_test_peers.h"

#include <cplat/base/result.h>
#include <cplat/clock/timespan.h>
#include <cplat/crt/stdio.h>
#include <cplat/crt/stdlib.h>
#include <cplat/net/endpoint.h>
#include <cplat/sync/sync.h>
#include <porter/porter_result.h>
#include <assert.h>
#include <inttypes.h>
#include <string.h>

/** 一覧の領域を最初に確保する件数。足りなくなるたびに 2 倍にします。 */
#define INITIAL_CAPACITY 16U
/** サービスを開く関数が戻るまで、通知の処理を待たせる時間の上限 [ms]。 */
#define OPEN_WAIT_LIMIT_MS 1000

static_assert(INITIAL_CAPACITY >= 1U, "porter-test: INITIAL_CAPACITY must be positive");
static_assert(OPEN_WAIT_LIMIT_MS >= 1, "porter-test: OPEN_WAIT_LIMIT_MS must be positive");
static_assert(PORTER_TEST_PEER_TEXT_SIZE >=
                  sizeof("[メンバー 4294967295@ peer_id=18446744073709551615] ") + POTR_ADDR_SIZE,
              "porter-test: PORTER_TEST_PEER_TEXT_SIZE too small");

/** 一覧の状態です。 */
typedef enum peers_state
{
    PEERS_STATE_INACTIVE = 0, /**< 参加者の役割でサービスを開いていない。 */
    PEERS_STATE_OPENING = 1,  /**< サービスを開いている途中で、ハンドルがまだない。 */
    PEERS_STATE_OPEN = 2      /**< ハンドルを受け取った。 */
} peers_state;

static int ensure_sync_objects(void);
static void wait_for_handle(void);
static porter_test_peer *find_or_add_peer(potr_peer_id peer_id);
static porter_test_peer *find_peer(potr_peer_id peer_id);
static void load_peer_info(porter_test_peer *peer);
static void remove_replaced_station(const porter_test_peer *peer);
static int has_common_address(const potr_peer_info *left, const potr_peer_info *right);
static int reserve_one(void);
static void lock_peers(void);
static void unlock_peers(void);

/** 一覧の全変数を保護するロック。通知の処理と競合しないように、プロセスの終了まで破棄しない。 */
static cplat_local_lock *s_lock = NULL;

/** ハンドルを受け取ったことを、待っている通知の処理へ知らせる条件変数。 */
static cplat_condvar *s_handle_ready = NULL;

/** 一覧の状態。 */
static peers_state s_state = PEERS_STATE_INACTIVE;

/** ハンドルを待つ時間を使い切ったかどうか。使い切った後の通知は待たせない。 */
static int s_is_wait_expired = 0;

/** 開いているサービスのハンドル。 */
static potr_context *s_handle = NULL;

/** 相手の配列。 */
static porter_test_peer *s_peers = NULL;

/** 相手の件数。 */
static size_t s_peer_count = 0U;

/** 相手の配列の要素数。 */
static size_t s_peer_capacity = 0U;

/* Doxygen コメントは、宣言に記載 */

void porter_test_burst_receive_add(porter_test_burst_receive *receive, uint32_t sequence, uint32_t total)
{
    if (sequence == 0U)
    {
        receive->expected_total = total;
        receive->next_sequence = 0U;
        receive->received = 0U;
        receive->out_of_order = 0U;
    }

    if (sequence != receive->next_sequence)
    {
        receive->out_of_order++;
    }

    receive->next_sequence = sequence + 1U;
    receive->received++;
}

/* Doxygen コメントは、宣言に記載 */

int porter_test_peers_begin(void)
{
    int result = ensure_sync_objects();

    if (result != CPLAT_OK)
    {
        return result;
    }

    lock_peers();
    s_state = PEERS_STATE_OPENING;
    s_is_wait_expired = 0;
    s_handle = NULL;
    s_peer_count = 0U;
    unlock_peers();

    return CPLAT_OK;
}

/* Doxygen コメントは、宣言に記載 */

int porter_test_peers_set_handle(potr_context *handle)
{
    potr_peer_id peer_id;
    potr_peer_info info;
    int result = CPLAT_OK;

    lock_peers();
    s_handle = handle;
    s_state = PEERS_STATE_OPEN;

    /*
     * peer_id はサービスごとに 1 から順に割り当てられ、固定の相手の分はサービスを開いた時点で割り当て済みである。
     * 固定の相手の peer_id は変わらないため、1 から欠番までを調べると、名簿の固定の相手がすべてそろう。
     * 範囲の端局をすでに認識している場合は、その分も一覧に入る。
     */
    for (peer_id = 1U; potr_peer_get_info(handle, peer_id, &info) == POTR_OK; peer_id++)
    {
        if (find_or_add_peer(peer_id) == NULL)
        {
            result = CPLAT_ERR_OUT_OF_MEMORY;
            break;
        }
    }

    cplat_condvar_broadcast(s_handle_ready);
    unlock_peers();

    return result;
}

/* Doxygen コメントは、宣言に記載 */

void porter_test_peers_end(void)
{
    if (s_lock == NULL)
    {
        return;
    }

    lock_peers();
    s_state = PEERS_STATE_INACTIVE;
    s_handle = NULL;
    cplat_free(s_peers);
    s_peers = NULL;
    s_peer_count = 0U;
    s_peer_capacity = 0U;
    unlock_peers();
}

/* Doxygen コメントは、宣言に記載 */

void porter_test_peers_note_event(potr_peer_id peer_id, potr_event event, char *label, size_t label_size)
{
    porter_test_peer unknown_peer = {0};
    const porter_test_peer *labeled_peer = &unknown_peer;
    porter_test_peer *peer;
    char name[PORTER_TEST_PEER_TEXT_SIZE];

    label[0] = '\0';

    if (s_lock == NULL || peer_id == POTR_PEER_NA)
    {
        return;
    }

    lock_peers();

    if (s_state == PEERS_STATE_INACTIVE)
    {
        unlock_peers();
        return;
    }

    wait_for_handle();
    peer = find_or_add_peer(peer_id);
    if (peer != NULL)
    {
        /* 接続の通知では、経路ごとのアドレスが増えたり替わったりするため、取得し直す。 */
        if (peer->has_info == 0 || event == POTR_EVENT_CONNECTED || event == POTR_EVENT_PATH_CONNECTED)
        {
            load_peer_info(peer);
        }

        if (event == POTR_EVENT_CONNECTED)
        {
            peer->is_connected = 1;
        }
        else if (event == POTR_EVENT_DISCONNECTED)
        {
            peer->is_connected = 0;
        }

        labeled_peer = peer;
    }

    porter_test_peer_format(name, sizeof(name), labeled_peer);
    unlock_peers();

    /* 容量は最長の表記が収まる大きさであり、失敗しても表示が欠けるだけのため、戻り値は明示的に破棄する。 */
    (void)cplat_snprintf(label, label_size, "[メンバー %s peer_id=%" PRIu64 "] ", name, peer_id);
}

/* Doxygen コメントは、宣言に記載 */

int porter_test_peers_add_burst(potr_peer_id peer_id, uint32_t sequence, uint32_t total, porter_test_peer *peer_out)
{
    porter_test_peer *peer;
    int result = CPLAT_ERR_NOT_FOUND;

    lock_peers();
    peer = find_peer(peer_id);
    if (peer != NULL)
    {
        porter_test_burst_receive_add(&peer->burst, sequence, total);
        *peer_out = *peer;
        result = CPLAT_OK;
    }

    unlock_peers();

    return result;
}

/* Doxygen コメントは、宣言に記載 */

int porter_test_peers_get(potr_peer_id peer_id, porter_test_peer *peer_out)
{
    const porter_test_peer *peer;
    int result = CPLAT_ERR_NOT_FOUND;

    lock_peers();
    peer = find_peer(peer_id);
    if (peer != NULL)
    {
        *peer_out = *peer;
        result = CPLAT_OK;
    }

    unlock_peers();

    return result;
}

/* Doxygen コメントは、宣言に記載 */

size_t porter_test_peers_count(void)
{
    size_t count;

    lock_peers();
    count = s_peer_count;
    unlock_peers();

    return count;
}

/* Doxygen コメントは、宣言に記載 */

int porter_test_peers_snapshot(porter_test_peer **peers_out, size_t *count_out)
{
    porter_test_peer *peers = NULL;
    size_t i;
    int result = CPLAT_OK;

    *peers_out = NULL;
    *count_out = 0U;

    lock_peers();

    if (s_peer_count > 0U)
    {
        peers = (porter_test_peer *)cplat_calloc(s_peer_count, sizeof(*peers));
        if (peers == NULL)
        {
            result = CPLAT_ERR_OUT_OF_MEMORY;
        }
        else
        {
            for (i = 0U; i < s_peer_count; i++)
            {
                load_peer_info(&s_peers[i]);
                peers[i] = s_peers[i];
            }

            *peers_out = peers;
            *count_out = s_peer_count;
        }
    }

    unlock_peers();

    return result;
}

/* Doxygen コメントは、宣言に記載 */

int porter_test_peers_find_station(uint32_t member_id, const char *address, potr_peer_id *peer_id_out)
{
    uint32_t wanted = 0U;
    size_t i;
    size_t path;
    int is_connected_found = 0;
    int result = CPLAT_ERR_NOT_FOUND;

    if (cplat_ipv4_parse(address, &wanted) != CPLAT_OK)
    {
        return CPLAT_ERR_NOT_FOUND;
    }

    lock_peers();

    for (i = 0U; i < s_peer_count && !is_connected_found; i++)
    {
        const porter_test_peer *peer = &s_peers[i];

        if (peer->has_info == 0 || peer->is_fixed != 0 || peer->info.member_id != member_id)
        {
            continue;
        }

        for (path = 0U; path < peer->info.path_count; path++)
        {
            uint32_t known = 0U;

            if (cplat_ipv4_parse(peer->info.paths[path].address, &known) == CPLAT_OK && known == wanted)
            {
                *peer_id_out = peer->peer_id;
                is_connected_found = peer->is_connected;
                result = CPLAT_OK;
                break;
            }
        }
    }

    unlock_peers();

    return result;
}

/* Doxygen コメントは、宣言に記載 */

void porter_test_peer_format(char *dest, size_t dest_size, const porter_test_peer *peer)
{
    /* 容量は最長の表記が収まる大きさであり、失敗しても表示が欠けるだけのため、この関数の cplat_snprintf の戻り値は明示的に破棄する。 */
    if (peer->has_info == 0)
    {
        (void)cplat_snprintf(dest, dest_size, "?");
    }
    else if (peer->is_fixed != 0 || peer->info.path_count == 0U)
    {
        (void)cplat_snprintf(dest, dest_size, "%" PRIu32, peer->info.member_id);
    }
    else
    {
        (void)cplat_snprintf(dest, dest_size, "%" PRIu32 "@%s", peer->info.member_id, peer->info.paths[0].address);
    }
}

/* ロックと条件変数を、最初の 1 回だけ作る。サービスを開く前に対話コマンドのスレッドだけが呼び出すため、競合しない。 */
static int ensure_sync_objects(void)
{
    int result;

    if (s_handle_ready == NULL)
    {
        result = cplat_condvar_create(&s_handle_ready);
        if (result != CPLAT_OK)
        {
            s_handle_ready = NULL;
            return result;
        }
    }

    if (s_lock == NULL)
    {
        result = cplat_local_lock_create(&s_lock);
        if (result != CPLAT_OK)
        {
            s_lock = NULL;
            return result;
        }
    }

    return CPLAT_OK;
}

/*
 * サービスを開く関数がまだ戻っていない場合に、ハンドルが渡されるまで待つ。ロックを保持して呼び出す。
 * 開く処理に失敗した場合は、porter が通知の完了を待ってから戻るため、期限を設けないと互いに待ち続ける。
 */
static void wait_for_handle(void)
{
    cplat_timespan limit = {0};

    if (cplat_timespan_from_milliseconds(OPEN_WAIT_LIMIT_MS, &limit) != CPLAT_OK)
    {
        return;
    }

    while (s_state == PEERS_STATE_OPENING && !s_is_wait_expired)
    {
        if (cplat_condvar_wait(s_handle_ready, s_lock, limit) != CPLAT_OK)
        {
            s_is_wait_expired = 1;
        }
    }
}

/* peer_id の相手を返す。一覧になければ加える。領域を確保できない場合は NULL を返す。ロックを保持して呼び出す。 */
static porter_test_peer *find_or_add_peer(potr_peer_id peer_id)
{
    porter_test_peer added = {0};
    porter_test_peer *peer = find_peer(peer_id);

    if (peer != NULL)
    {
        return peer;
    }

    added.peer_id = peer_id;
    load_peer_info(&added);
    remove_replaced_station(&added);

    if (reserve_one() != CPLAT_OK)
    {
        return NULL;
    }

    peer = &s_peers[s_peer_count];
    *peer = added;
    s_peer_count++;

    return peer;
}

/* peer_id の相手を一覧から探す。なければ NULL を返す。ロックを保持して呼び出す。 */
static porter_test_peer *find_peer(potr_peer_id peer_id)
{
    size_t i;

    for (i = 0U; i < s_peer_count; i++)
    {
        if (s_peers[i].peer_id == peer_id)
        {
            return &s_peers[i];
        }
    }

    return NULL;
}

/*
 * メンバー ID と経路ごとのアドレスを取得する。ロックを保持して呼び出す。
 * 取得できない場合 (ハンドルがまだない、範囲の端局の記録が解放された、サービスを閉じている途中) は、前の内容を残す。
 */
static void load_peer_info(porter_test_peer *peer)
{
    potr_peer_info info;
    potr_peer_id fixed_peer_id = POTR_PEER_NA;

    if (s_handle == NULL || potr_peer_get_info(s_handle, peer->peer_id, &info) != POTR_OK)
    {
        return;
    }

    peer->info = info;
    peer->has_info = 1;

    /* 固定の相手だけが、メンバー ID から peer_id を検索できる。 */
    if (potr_peer_find_by_member(s_handle, info.member_id, &fixed_peer_id) == POTR_OK && fixed_peer_id == peer->peer_id)
    {
        peer->is_fixed = 1;
    }
}

/*
 * 範囲の端局が新しい peer_id で接続し直したときに、同じ端局の切断済みの古い記録を一覧から除く。
 * 除かないと、範囲の端局が接続し直すたびに一覧が増え続ける。ロックを保持して呼び出す。
 */
static void remove_replaced_station(const porter_test_peer *peer)
{
    size_t source;
    size_t kept = 0U;

    if (peer->has_info == 0 || peer->is_fixed != 0)
    {
        return;
    }

    for (source = 0U; source < s_peer_count; source++)
    {
        const porter_test_peer *existing = &s_peers[source];

        if (existing->has_info != 0 && existing->is_fixed == 0 && existing->is_connected == 0 &&
            existing->info.member_id == peer->info.member_id && has_common_address(&existing->info, &peer->info))
        {
            continue;
        }

        if (kept != source)
        {
            s_peers[kept] = *existing;
        }

        kept++;
    }

    s_peer_count = kept;
}

/* 同じ経路に同じアドレスを持つかどうかを返す。 */
static int has_common_address(const potr_peer_info *left, const potr_peer_info *right)
{
    size_t i;
    size_t j;

    for (i = 0U; i < left->path_count; i++)
    {
        for (j = 0U; j < right->path_count; j++)
        {
            if (left->paths[i].path_index == right->paths[j].path_index &&
                strcmp(left->paths[i].address, right->paths[j].address) == 0)
            {
                return 1;
            }
        }
    }

    return 0;
}

/* 相手 1 件を加えられるように、配列の空きを確保する。ロックを保持して呼び出す。 */
static int reserve_one(void)
{
    porter_test_peer *peers;
    size_t capacity = INITIAL_CAPACITY;

    if (s_peer_count < s_peer_capacity)
    {
        return CPLAT_OK;
    }

    if (s_peer_capacity > 0U)
    {
        if (s_peer_capacity > SIZE_MAX / 2U)
        {
            return CPLAT_ERR_OUT_OF_MEMORY;
        }

        capacity = s_peer_capacity * 2U;
    }

    /* cplat_calloc() は、要素数と大きさの積のオーバーフローを失敗として返す。 */
    peers = (porter_test_peer *)cplat_calloc(capacity, sizeof(*peers));
    if (peers == NULL)
    {
        return CPLAT_ERR_OUT_OF_MEMORY;
    }

    if (s_peer_count > 0U)
    {
        memcpy(peers, s_peers, s_peer_count * sizeof(*peers));
    }

    cplat_free(s_peers);
    s_peers = peers;
    s_peer_capacity = capacity;

    return CPLAT_OK;
}

/* 一覧のロックを取得する。無期限の待機は、有効なロックに対して失敗しないため、戻り値は明示的に破棄する。 */
static void lock_peers(void)
{
    (void)cplat_local_lock_lock(s_lock, cplat_timespan_infinity());
}

/* 一覧のロックを解放する。 */
static void unlock_peers(void)
{
    cplat_local_lock_unlock(s_lock);
}
