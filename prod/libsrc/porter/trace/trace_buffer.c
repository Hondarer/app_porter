/**
 *******************************************************************************
 *  @file           trace_buffer.c
 *  @brief          通信記録の未出力の記録を保持し、使用率による送出の抑制と書き出しの停滞を判定します。
 *******************************************************************************
 */

#include <string.h>

#include <cplat/crt/stdlib.h>

#include <porter/porter_result.h>
#include <porter/trace/trace_buffer.h>

/** 停滞と判定する経過時間 [ns]。 */
#define STALL_NANOSECONDS ((int64_t)POTR_TRACE_BUFFER_STALL_MILLISECONDS * (int64_t)1000000)

/** 1 秒のナノ秒数。 */
#define NANOSECONDS_PER_SECOND ((int64_t)1000000000)

/**
 *  @brief          抑制中に、最後の進捗から停滞の時間が過ぎていれば、受付を止めて抑制を解除します。
 *  @param[in,out]  buffer  保持領域。ロックを保持して呼びます。
 *  @param[in]      now     現在の単調時刻。
 *  @return         停滞を検出して受付を止めた場合は 1、それ以外は 0。
 */
static int detect_stall_locked(potr_internal_trace_buffer *buffer, const cplat_monotonic_time *now);

/**
 *  @brief          最も古い記録を 1 件取り除きます。
 *  @param[in,out]  buffer  保持領域。ロックを保持し、記録が 1 件以上ある状態で呼びます。
 */
static void remove_head_locked(potr_internal_trace_buffer *buffer);

/**
 *  @brief          使用率が解除のしきい値以下であれば、送出の抑制を解除します。
 *  @param[in,out]  buffer  保持領域。ロックを保持して呼びます。
 */
static void release_if_low_locked(potr_internal_trace_buffer *buffer);

/**
 *  @brief          使用量が、上限に対する指定の割合以上かを返します。
 *  @param[in]      buffer   保持領域。
 *  @param[in]      percent  割合 [%]。
 *  @return         使用量 × 100 が 上限 × 割合 以上であれば 1、それ以外は 0。
 */
static int usage_at_least(const potr_internal_trace_buffer *buffer, unsigned int percent);

static void set_mode(potr_internal_trace_buffer *buffer, potr_internal_trace_buffer_mode mode);
static void set_suppressing(potr_internal_trace_buffer *buffer, int suppressing);
static void ring_write(potr_internal_trace_buffer *buffer, size_t position, const void *data, size_t size);
static void ring_read(const potr_internal_trace_buffer *buffer, size_t position, void *out, size_t size);
static void ring_read_record_info(const potr_internal_trace_buffer *buffer, size_t position, uint32_t *size_out,
                                  uint32_t *generation_out);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_buffer_init(potr_internal_trace_buffer *buffer, uint64_t capacity, int suppress_capable)
{
    if (buffer == NULL || capacity == 0U || capacity > (uint64_t)SIZE_MAX)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    memset(buffer, 0, sizeof(*buffer));

    if (cplat_local_lock_create(&buffer->lock) != CPLAT_OK)
    {
        buffer->lock = NULL;
        return POTR_ERR_OUT_OF_MEMORY;
    }

    buffer->capacity = (size_t)capacity;
    set_mode(buffer, POTR_TRACE_BUFFER_MODE_OFF);
    buffer->suppress_capable = (suppress_capable != 0) ? 1 : 0;
    cplat_atomic_store_i32(&buffer->suppressing, 0, CPLAT_MEMORY_ORDER_RELEASE);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_buffer_dispose(potr_internal_trace_buffer *buffer)
{
    if (buffer == NULL || buffer->lock == NULL)
    {
        return;
    }

    cplat_local_lock_dispose(buffer->lock);
    buffer->lock = NULL;

    if (buffer->ring != NULL)
    {
        cplat_free(buffer->ring);
        buffer->ring = NULL;
    }

    buffer->used = 0U;
    buffer->record_count = 0U;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_buffer_start(potr_internal_trace_buffer *buffer)
{
    int ret = POTR_OK;

    cplat_local_lock_lock(buffer->lock, cplat_timespan_infinity());

    if (buffer->ring == NULL)
    {
        buffer->ring = (uint8_t *)cplat_malloc(buffer->capacity);
    }

    if (buffer->ring == NULL)
    {
        ret = POTR_ERR_OUT_OF_MEMORY;
    }
    else
    {
        set_mode(buffer, POTR_TRACE_BUFFER_MODE_ACCEPTING);
        buffer->halted = 0;
    }

    cplat_local_lock_unlock(buffer->lock);

    return ret;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_buffer_stop(potr_internal_trace_buffer *buffer)
{
    cplat_local_lock_lock(buffer->lock, cplat_timespan_infinity());
    set_mode(buffer, POTR_TRACE_BUFFER_MODE_OFF);
    set_suppressing(buffer, 0);
    cplat_local_lock_unlock(buffer->lock);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_buffer_set_closing(potr_internal_trace_buffer *buffer)
{
    cplat_local_lock_lock(buffer->lock, cplat_timespan_infinity());
    buffer->closing = 1;
    set_suppressing(buffer, 0);
    cplat_local_lock_unlock(buffer->lock);
}

/* Doxygen コメントは、宣言に記載 */

uint32_t potr_internal_trace_buffer_advance_generation(potr_internal_trace_buffer *buffer)
{
    uint32_t generation;

    cplat_local_lock_lock(buffer->lock, cplat_timespan_infinity());
    buffer->generation++;
    generation = buffer->generation;
    cplat_local_lock_unlock(buffer->lock);

    return generation;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_buffer_push(potr_internal_trace_buffer *buffer, const potr_internal_trace_buffer_part *parts,
                                    size_t part_count, const cplat_monotonic_time *now, int *stalled_out)
{
    int result;
    size_t length = 0U;
    size_t needed;
    size_t i;

    *stalled_out = 0;

    for (i = 0U; i < part_count; i++)
    {
        length += parts[i].size;
    }

    needed = length + POTR_TRACE_BUFFER_RECORD_OVERHEAD;

    cplat_local_lock_lock(buffer->lock, cplat_timespan_infinity());

    /* 抑制中の記録の受付は、停滞を検出する契機の 1 つである。停滞を検出した呼び出しの記録は受け付けない。 */
    *stalled_out = detect_stall_locked(buffer, now);

    if (buffer->mode == (int)POTR_TRACE_BUFFER_MODE_OFF)
    {
        result = (int)POTR_TRACE_BUFFER_PUSH_IGNORED;
    }
    else if (buffer->mode == (int)POTR_TRACE_BUFFER_MODE_HALTED || length > (size_t)UINT32_MAX ||
             needed > buffer->capacity - buffer->used)
    {
        buffer->dropped_count++;
        result = (int)POTR_TRACE_BUFFER_PUSH_DROPPED;
    }
    else
    {
        uint8_t info[POTR_TRACE_BUFFER_RECORD_OVERHEAD];
        uint32_t length32 = (uint32_t)length;
        size_t position = (buffer->head + buffer->used) % buffer->capacity;

        memcpy(info, &length32, sizeof(length32));
        memcpy(info + sizeof(length32), &buffer->generation, sizeof(buffer->generation));
        ring_write(buffer, position, info, sizeof(info));
        position = (position + sizeof(info)) % buffer->capacity;

        for (i = 0U; i < part_count; i++)
        {
            ring_write(buffer, position, parts[i].data, parts[i].size);
            position = (position + parts[i].size) % buffer->capacity;
        }

        buffer->used += needed;
        buffer->record_count++;
        result = (int)POTR_TRACE_BUFFER_PUSH_ACCEPTED;

        /* 抑制は、使用率が上昇してしきい値に達した時点で始め、その時点から停滞時間を測る。 */
        if (buffer->suppress_capable != 0 && buffer->closing == 0 &&
            cplat_atomic_load_i32(&buffer->suppressing, CPLAT_MEMORY_ORDER_RELAXED) == 0 &&
            usage_at_least(buffer, POTR_TRACE_BUFFER_SUPPRESS_PERCENT) != 0)
        {
            buffer->progress_at = *now;
            set_suppressing(buffer, 1);
        }
    }

    cplat_local_lock_unlock(buffer->lock);

    return result;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_buffer_poll_stall(potr_internal_trace_buffer *buffer, const cplat_monotonic_time *now)
{
    int stalled;

    /* 抑制していない間は、ロックを取得せずに戻る (通信スレッドの周期処理の負担を避ける)。 */
    if (cplat_atomic_load_i32(&buffer->suppressing, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        return 0;
    }

    cplat_local_lock_lock(buffer->lock, cplat_timespan_infinity());
    stalled = detect_stall_locked(buffer, now);
    cplat_local_lock_unlock(buffer->lock);

    return stalled;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_buffer_peek(potr_internal_trace_buffer *buffer, uint8_t *out, size_t out_capacity,
                                    size_t soft_limit, size_t *bytes_out, uint64_t *record_count_out,
                                    uint32_t *generation_out)
{
    int ret = POTR_OK;
    size_t position;
    size_t bytes = 0U;
    uint64_t count = 0U;
    uint32_t first_generation = 0U;

    cplat_local_lock_lock(buffer->lock, cplat_timespan_infinity());

    position = buffer->head;

    while (count < buffer->record_count)
    {
        uint32_t length = 0U;
        uint32_t generation = 0U;

        ring_read_record_info(buffer, position, &length, &generation);

        if (count == 0U)
        {
            first_generation = generation;

            if ((size_t)length > out_capacity)
            {
                bytes = (size_t)length;
                ret = POTR_ERR_FULL;
                break;
            }
        }
        else if (generation != first_generation || bytes + (size_t)length > soft_limit ||
                 bytes + (size_t)length > out_capacity)
        {
            break;
        }

        position = (position + POTR_TRACE_BUFFER_RECORD_OVERHEAD) % buffer->capacity;
        ring_read(buffer, position, out + bytes, (size_t)length);
        position = (position + (size_t)length) % buffer->capacity;
        bytes += (size_t)length;
        count++;
    }

    cplat_local_lock_unlock(buffer->lock);

    *bytes_out = bytes;
    *record_count_out = count;
    *generation_out = first_generation;

    return ret;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_buffer_consume(potr_internal_trace_buffer *buffer, uint64_t record_count,
                                        const cplat_monotonic_time *now)
{
    uint64_t i;

    cplat_local_lock_lock(buffer->lock, cplat_timespan_infinity());

    for (i = 0U; i < record_count && buffer->record_count > 0U; i++)
    {
        remove_head_locked(buffer);
    }

    buffer->progress_at = *now;
    release_if_low_locked(buffer);

    cplat_local_lock_unlock(buffer->lock);
}

/* Doxygen コメントは、宣言に記載 */

uint64_t potr_internal_trace_buffer_discard_all(potr_internal_trace_buffer *buffer)
{
    uint64_t discarded;

    cplat_local_lock_lock(buffer->lock, cplat_timespan_infinity());
    discarded = buffer->record_count;
    buffer->head = 0U;
    buffer->used = 0U;
    buffer->record_count = 0U;
    release_if_low_locked(buffer);
    cplat_local_lock_unlock(buffer->lock);

    return discarded;
}

/* Doxygen コメントは、宣言に記載 */

uint64_t potr_internal_trace_buffer_take_dropped(potr_internal_trace_buffer *buffer)
{
    uint64_t dropped;

    cplat_local_lock_lock(buffer->lock, cplat_timespan_infinity());
    dropped = buffer->dropped_count;
    buffer->dropped_count = 0U;
    cplat_local_lock_unlock(buffer->lock);

    return dropped;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_buffer_get_state(potr_internal_trace_buffer *buffer, int *mode_out, size_t *used_out,
                                          uint64_t *record_count_out)
{
    cplat_local_lock_lock(buffer->lock, cplat_timespan_infinity());

    if (mode_out != NULL)
    {
        *mode_out = buffer->mode;
    }

    if (used_out != NULL)
    {
        *used_out = buffer->used;
    }

    if (record_count_out != NULL)
    {
        *record_count_out = buffer->record_count;
    }

    cplat_local_lock_unlock(buffer->lock);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_buffer_was_halted(potr_internal_trace_buffer *buffer)
{
    int halted;

    cplat_local_lock_lock(buffer->lock, cplat_timespan_infinity());
    halted = buffer->halted;
    cplat_local_lock_unlock(buffer->lock);

    return halted;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_buffer_is_suppressing(const potr_internal_trace_buffer *buffer)
{
    return (cplat_atomic_load_i32(&buffer->suppressing, CPLAT_MEMORY_ORDER_ACQUIRE) != 0) ? 1 : 0;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_trace_buffer_is_accepting(const potr_internal_trace_buffer *buffer)
{
    return (int)cplat_atomic_load_i32(&buffer->accepting, CPLAT_MEMORY_ORDER_ACQUIRE);
}

/* Doxygen コメントは、宣言に記載 */

static int detect_stall_locked(potr_internal_trace_buffer *buffer, const cplat_monotonic_time *now)
{
    int64_t elapsed;

    if (cplat_atomic_load_i32(&buffer->suppressing, CPLAT_MEMORY_ORDER_RELAXED) == 0)
    {
        return 0;
    }

    elapsed = (now->tv_sec - buffer->progress_at.tv_sec) * NANOSECONDS_PER_SECOND +
              (now->tv_nsec - buffer->progress_at.tv_nsec);
    if (elapsed < STALL_NANOSECONDS)
    {
        return 0;
    }

    /* 受付済みの記録は保持し、新しい記録の受付だけを止める。以後の記録は欠落として数える。 */
    set_mode(buffer, POTR_TRACE_BUFFER_MODE_HALTED);
    set_suppressing(buffer, 0);
    buffer->halted = 1;

    return 1;
}

/* Doxygen コメントは、宣言に記載 */

static void remove_head_locked(potr_internal_trace_buffer *buffer)
{
    uint32_t length = 0U;
    uint32_t generation = 0U;
    size_t record_size;

    ring_read_record_info(buffer, buffer->head, &length, &generation);
    record_size = (size_t)length + POTR_TRACE_BUFFER_RECORD_OVERHEAD;
    buffer->head = (buffer->head + record_size) % buffer->capacity;
    buffer->used -= record_size;
    buffer->record_count--;
}

/* Doxygen コメントは、宣言に記載 */

static void release_if_low_locked(potr_internal_trace_buffer *buffer)
{
    /* 使用量 × 100 が 上限 × 50 以下、すなわち解除のしきい値を「超える」とは言えない場合に解除する。 */
    if (cplat_atomic_load_i32(&buffer->suppressing, CPLAT_MEMORY_ORDER_RELAXED) != 0 &&
        (uint64_t)buffer->used * 100U <= (uint64_t)buffer->capacity * POTR_TRACE_BUFFER_RELEASE_PERCENT)
    {
        set_suppressing(buffer, 0);
    }
}

/* Doxygen コメントは、宣言に記載 */

static int usage_at_least(const potr_internal_trace_buffer *buffer, unsigned int percent)
{
    return ((uint64_t)buffer->used * 100U >= (uint64_t)buffer->capacity * percent) ? 1 : 0;
}

/* 受付の状態を変える。ロックなしで読み取る値も合わせる。ロックを保持して呼ぶ (初期化の間を除く)。 */
static void set_mode(potr_internal_trace_buffer *buffer, potr_internal_trace_buffer_mode mode)
{
    buffer->mode = (int)mode;
    cplat_atomic_store_i32(&buffer->accepting, (int32_t)(mode == POTR_TRACE_BUFFER_MODE_ACCEPTING),
                           CPLAT_MEMORY_ORDER_RELEASE);
}

static void set_suppressing(potr_internal_trace_buffer *buffer, int suppressing)
{
    cplat_atomic_store_i32(&buffer->suppressing, suppressing, CPLAT_MEMORY_ORDER_RELEASE);
}

/* リング バッファーの末尾をまたぐ場合は、2 回に分けて複製する。 */
static void ring_write(potr_internal_trace_buffer *buffer, size_t position, const void *data, size_t size)
{
    size_t first = buffer->capacity - position;

    if (size == 0U)
    {
        return;
    }

    if (first > size)
    {
        first = size;
    }

    memcpy(buffer->ring + position, data, first);

    if (first < size)
    {
        memcpy(buffer->ring, (const uint8_t *)data + first, size - first);
    }
}

static void ring_read(const potr_internal_trace_buffer *buffer, size_t position, void *out, size_t size)
{
    size_t first = buffer->capacity - position;

    if (size == 0U)
    {
        return;
    }

    if (first > size)
    {
        first = size;
    }

    memcpy(out, buffer->ring + position, first);

    if (first < size)
    {
        memcpy((uint8_t *)out + first, buffer->ring, size - first);
    }
}

static void ring_read_record_info(const potr_internal_trace_buffer *buffer, size_t position, uint32_t *size_out,
                                  uint32_t *generation_out)
{
    uint8_t info[POTR_TRACE_BUFFER_RECORD_OVERHEAD];

    ring_read(buffer, position, info, sizeof(info));
    memcpy(size_out, info, sizeof(*size_out));
    memcpy(generation_out, info + sizeof(*size_out), sizeof(*generation_out));
}
