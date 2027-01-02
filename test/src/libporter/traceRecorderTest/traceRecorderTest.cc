/**
 *******************************************************************************
 *  @file           traceRecorderTest.cc
 *  @brief          通信記録の受付から記録ファイルへの書き出しまでの単体テストです。
 *
 *  記録点の代わりに、テストから potr_internal_trace_recorder_record() を呼び出します。\n
 *  トレースのスレッドは実際に起動します。単調時計、ファイルの作成と書き込み、診断出力、スレッドの操作は、
 *  テスト フィクスチャーが持つ値に従って動く既定動作を SetUp で設定し、テストの途中では値だけを変えます
 *  (ほかのスレッドが mock を呼び出している間に、既定動作を設定し直さないためです)。
 *******************************************************************************
 */

#include <cplat/base/platform.h>

#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>

#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/porter_result.h>
#include <porter/trace/trace_buffer.h>
#include <porter/trace/trace_format.h>
#include <porter/trace/trace_recorder.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if defined(PLATFORM_LINUX)
    #include <signal.h>
    #include <sys/types.h>
    #include <sys/wait.h>
    #include <unistd.h>
#endif /* PLATFORM_LINUX */

using namespace testing;

namespace
{
const int64_t kServiceId = 1031;
const int64_t kNanosecondsPerSecond = 1000000000;
const int64_t kNanosecondsPerMillisecond = 1000000;

uint16_t le16(const uint8_t *p)
{
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

uint32_t le32(const uint8_t *p)
{
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

uint64_t le64(const uint8_t *p)
{
    return static_cast<uint64_t>(le32(p)) | (static_cast<uint64_t>(le32(p + 4)) << 32);
}

/* 記録ファイルから読み取った記録 1 件です。 */
struct entry
{
    uint64_t dropped;   /* 欠落した件数 */
    uint64_t discarded; /* 捨てた件数 */
    int kind;           /* 1: パケット、2: 集計 */
    int reason;         /* 集計を残した理由 */
    uint32_t seq_num;   /* パケット通番 (テストでは記録の識別に使う) */
    uint32_t saved;     /* 保存した本文の長さ */
    uint32_t original;  /* 元の本文の長さ */
    uint32_t pad;       /* 明示的アラインメントです。 */
};

struct logged
{
    std::string format;
    int64_t level;
};

/* 相手への要求に使う資源の代わりです。確保と解放の回数を数えます。 */
std::atomic<int64_t> resource_created{0};
std::atomic<int64_t> resource_destroyed{0};
std::atomic<int64_t> resource_fail{0};

void *create_fake_resource(void)
{
    if (resource_fail.load() != 0)
    {
        return nullptr;
    }

    resource_created++;

    return new int64_t(0);
}

void destroy_fake_resource(void *resource)
{
    resource_destroyed++;
    delete static_cast<int64_t *>(resource);
}

const potr_internal_trace_request_resource_ops kFakeResourceOps = {create_fake_resource, destroy_fake_resource};

class TraceRecorderTest : public Test
{
  protected:
    void SetUp() override
    {
        resource_created.store(0);
        resource_destroyed.store(0);
        resource_fail.store(0);
        const TestInfo *info = UnitTest::GetInstance()->current_test_info();
        root = std::filesystem::absolute(std::string("tmp_tr_") + info->name());
        std::filesystem::remove_all(root);
        std::filesystem::create_directories(root / "out");
        std::filesystem::create_directories(root / "out2");
        trace_path = (root / "svc.trace.jsonc").string();
        out_dir = (root / "out").generic_string();
        out2_dir = (root / "out2").generic_string();
        body.assign(65535U, 0xB0U);

        ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
            .WillByDefault(
                [this](cplat_monotonic_time *out) -> int
                {
                    int64_t ns;
                    if (frozen.load() != 0)
                    {
                        ns = frozen_ns.load();
                    }
                    else
                    {
                        cplat_monotonic_time real;
                        delegate_real_cplat_monotonic_time_now(&real);
                        ns = real.tv_sec * kNanosecondsPerSecond + real.tv_nsec + offset_ns.load();
                    }
                    out->tv_sec = ns / kNanosecondsPerSecond;
                    out->tv_nsec = ns % kNanosecondsPerSecond;
                    now_calls++;
                    return CPLAT_OK;
                });
        ON_CALL(mock_cplat, cplat_path_get_disk_space(_, _, _))
            .WillByDefault(
                [this](const char *path, cplat_disk_space *space, cplat_error *detail) -> int
                {
                    int ret = CPLAT_OK;
                    {
                        std::lock_guard<std::mutex> guard{state_mutex};
                        space_path = path;
                    }
                    if (fail_space.load() != 0)
                    {
                        cplat_error_capture_errno(detail, EIO);
                        ret = CPLAT_ERR_UNKNOWN;
                    }
                    else
                    {
                        cplat_error_clear(detail);
                        /* 使える空き容量だけを比べることを確かめるため、ほかの値は常に大きくする。 */
                        space->total_size = UINT64_MAX;
                        space->free_size = UINT64_MAX;
                        space->available_size = available_space.load();
                    }
                    space_calls++;
                    return ret;
                });
        ON_CALL(mock_cplat, cplat_file_open(_, _, _, _))
            .WillByDefault(
                [this](cplat_file *file, const char *path, int flags, cplat_error *detail) -> int
                {
                    if (flags == CPLAT_FILE_OPEN_READ)
                    {
                        config_opens++;
                        if (fail_config_open.load() != 0)
                        {
                            cplat_error_clear(detail);
                            return CPLAT_ERR_UNKNOWN;
                        }
                    }
                    else
                    {
                        create_flags.store(flags);
                        create_calls++;
                        if (fail_create.load() != 0)
                        {
                            cplat_error_clear(detail);
                            return CPLAT_ERR_UNSUPPORTED;
                        }
                    }
                    return delegate_real_cplat_file_open(file, path, flags, detail);
                });
        ON_CALL(mock_cplat, cplat_file_write(_, _, _, _))
            .WillByDefault(
                [this](cplat_file *file, const void *data, size_t size, cplat_error *detail) -> int
                {
                    /* 先頭のブロック (60 バイト) と集計 (96 バイト) 以外を、パケットの記録の書き込みとして扱う。 */
                    bool is_packet_write =
                        (size != POTR_TRACE_FORMAT_FILE_HEADER_SIZE && size != POTR_TRACE_FORMAT_SUMMARY_BLOCK_SIZE);
                    if (is_packet_write)
                    {
                        {
                            std::lock_guard<std::mutex> guard{state_mutex};
                            packet_write_lengths.push_back(size);
                        }
                        if (fail_packet_writes.load() > 0)
                        {
                            fail_packet_writes--;
                            cplat_error_clear(detail);
                            return CPLAT_ERR_UNKNOWN;
                        }
                        std::unique_lock<std::mutex> lock{state_mutex};
                        if (gate_closed != 0)
                        {
                            blocked_writes++;
                            gate_cv.wait(lock, [this] { return gate_closed == 0 || gate_passes > 0; });
                            if (gate_closed != 0)
                            {
                                gate_passes--;
                            }
                        }
                    }
                    return delegate_real_cplat_file_write(file, data, size, detail);
                });
        ON_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _))
            .WillByDefault(
                [this](cplat_tracer *, cplat_trace_level level, const cplat_utc_time *, const char *format) -> int
                {
                    std::lock_guard<std::mutex> guard{state_mutex};
                    logs.push_back({format != nullptr ? format : "", static_cast<int64_t>(level)});
                    return CPLAT_OK;
                });
        ON_CALL(mock_cplat, cplat_thread_create_holding_module(_, _, _))
            .WillByDefault(
                [this](cplat_thread **thread, cplat_thread_fn func, void *arg) -> int
                {
                    holding_creates++;
                    if (fail_holding_create.load() != 0)
                    {
                        return CPLAT_ERR_UNKNOWN;
                    }
                    return delegate_real_cplat_thread_create_holding_module(thread, func, arg);
                });
        ON_CALL(mock_cplat, cplat_thread_join(_, _))
            .WillByDefault(
                [this](cplat_thread *thread, cplat_timespan timeout) -> int
                {
                    int ret = delegate_real_cplat_thread_join(thread, timeout);
                    joins_done++;
                    return ret;
                });
        ON_CALL(mock_cplat, cplat_thread_detach(_))
            .WillByDefault(
                [this](cplat_thread *thread)
                {
                    detaches++;
                    delegate_real_cplat_thread_detach(thread);
                });
        ON_CALL(mock_cplat, cplat_condvar_wait(_, _, _))
            .WillByDefault(
                [this](cplat_condvar *cv, cplat_local_lock *lock, cplat_timespan timeout) -> int
                {
                    condvar_waits++;
                    return delegate_real_cplat_condvar_wait(cv, lock, timeout);
                });
        ON_CALL(mock_cplat, cplat_condvar_dispose(_))
            .WillByDefault(
                [this](cplat_condvar *cv)
                {
                    delegate_real_cplat_condvar_dispose(cv);
                    condvar_disposes++;
                });
    }

    void TearDown() override
    {
        open_gate();

        if (recorder != nullptr)
        {
            frozen.store(0);
            potr_internal_trace_recorder_close(recorder);
        }

        std::filesystem::remove_all(root);
    }

    /*
     * サービス 1031 の記録を有効にする内容で、専用ファイルを書き換える。items には、output_dir 以外の項目を "キー": 値 の並びで渡す。
     * 製品は、更新日時と大きさのどちらも前と同じなら、変更がないと判断する。
     * 続けて書き換えると更新日時が同じになり得るため、末尾を空白で埋め、書き換えるたびに大きさを 1 バイトずつ増やす。
     */
    void write_config(const std::string &dir, const std::string &items = R"("verbosity": "full")", bool enabled = true)
    {
        std::string text = R"({ "1031": { "enabled": )" + std::string(enabled ? "true" : "false") +
                           R"(, "output_dir": ")" + dir + "\"";

        if (!items.empty())
        {
            text += ", " + items;
        }

        text += " } }";

        ASSERT_LT(text.size(), config_size);
        text.resize(config_size, ' ');
        config_size++;

        std::ofstream out(trace_path, std::ios::binary | std::ios::trunc);
        out << text;
    }

    int create(potr_type type = POTR_TYPE_UNICAST)
    {
        return potr_internal_trace_recorder_create(trace_path.c_str(), kServiceId, type, resource_ops, &recorder);
    }

    void close()
    {
        potr_internal_trace_recorder *target = recorder;
        recorder = nullptr;
        potr_internal_trace_recorder_close(target);
    }

    /* seq_num を識別に使う、本文 body_size バイトの送信の記録を 1 件渡す。 */
    void record(uint32_t seq_num, size_t body_size, uint8_t body_kind = POTR_TRACE_BODY_KIND_DATA)
    {
        potr_internal_trace_record rec;
        std::memset(&rec, 0, sizeof(rec));
        rec.direction = POTR_TRACE_DIRECTION_SEND;
        rec.body_kind = body_kind;
        rec.valid_fields = POTR_TRACE_RECORD_VALID_SEQ_NUM;
        rec.seq_num = seq_num;
        rec.body = body.data();
        rec.body_size = body_size;
        rec.wire_size = static_cast<uint32_t>(body_size + 44U);
        potr_internal_trace_recorder_record(recorder, &rec);
    }

    bool wait_until(const std::function<bool()> &predicate, int timeout_ms = 10000)
    {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);

        while (!predicate())
        {
            if (std::chrono::steady_clock::now() >= deadline)
            {
                return false;
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }

        return true;
    }

    /* 単調時計を milliseconds だけ進め、トレースのスレッドを起こす。 */
    void advance(int64_t milliseconds)
    {
        offset_ns.fetch_add(milliseconds * kNanosecondsPerMillisecond);
        potr_internal_trace_recorder_wake(recorder);
    }

    /*
     * 単調時計を 1 秒ずつ進め、空き容量を調べる処理を count 回待つ。
     * 次の処理が始まった時点で、前の処理の結果は適用済みである。2 以上を指定すると、結果が適用された後に戻る。
     */
    bool wait_space_checks(int count)
    {
        return wait_checks(space_calls, count);
    }

    /* 専用ファイルの確認を count 回待つ。ほかは wait_space_checks() と同じ。 */
    bool wait_config_checks(int count)
    {
        return wait_checks(config_opens, count);
    }

    bool wait_checks(const std::atomic<int64_t> &calls, int count)
    {
        for (int i = 0; i < count; i++)
        {
            const int64_t before = calls.load();
            advance(1000);

            if (!wait_until([&] { return calls.load() > before; }))
            {
                return false;
            }
        }

        return true;
    }

    std::string last_space_path()
    {
        std::lock_guard<std::mutex> guard{state_mutex};
        return space_path;
    }

    void close_gate()
    {
        std::lock_guard<std::mutex> guard{state_mutex};
        gate_closed = 1;
    }

    void open_gate()
    {
        {
            std::lock_guard<std::mutex> guard{state_mutex};
            gate_closed = 0;
        }

        gate_cv.notify_all();
    }

    /* 止まっている書き込みを 1 回だけ進める。 */
    void pass_one_write()
    {
        {
            std::lock_guard<std::mutex> guard{state_mutex};
            gate_passes++;
        }

        gate_cv.notify_all();
    }

    // [サブ手順 名前=TraceRecorderTest.PrepareStall]
    void prepare_stall()
    {
        frozen_ns.store(500 * kNanosecondsPerSecond); // [状態] - 単調時計を 500 秒で止める。
        frozen.store(1);

        // [状態] - メモリの上限を 1 MiB とする専用ファイルを作成する。
        write_config(out_dir, R"("verbosity": "full", "buffer_limit": 1048576)");
        ASSERT_EQ(POTR_OK, create()); // [状態確認] - recorder を作成できること。
        close_gate();                 // [状態] - パケットの記録の書き込みを止める。
        record(1U, 4U);               // [状態] - 通番 1 の記録を渡し、その書き込みが止まるまで待つ。

        // [状態確認] - 書き込みが止まること。
        ASSERT_TRUE(wait_until([this] { return blocked_writes.load() == 1; }));

        for (uint32_t i = 2U; i <= 15U; i++)
        {
            record(i, 60000U); // [状態] - 本文 60000 バイトの記録を 14 件渡す (使用率 80.3%。抑制が始まる)。
        }

        // [状態] - 単調時計を 1000 [ms] 進め、停滞を検出させて受付を止める。
        frozen_ns.fetch_add(1000 * kNanosecondsPerMillisecond);
        potr_internal_trace_recorder_poll(recorder);

        // [状態確認] - 記録の受付が止まっていること。
        ASSERT_EQ(0, potr_internal_trace_recorder_is_recording(recorder));

        // [状態確認] - 停滞を WARNING で診断出力に残していること。
        ASSERT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_WARNING, "no progress"));
    }
    // [サブ手順終了]

    /*
     * 単調時計が count 回読まれるまで待つ。書き込みが止まっている間に時計を読むのは、閉じる操作だけである。
     * 閉じる操作は、受付を終えた後と、終了を指示した後に、待ち始めの時刻を読む。
     */
    bool wait_clock_reads(int64_t count)
    {
        const int64_t target = now_calls.load() + count;
        return wait_until([this, target] { return now_calls.load() >= target; });
    }

    /*
     * 閉じる処理が、その段階の待機に入ってから、止めた単調時計を 1 秒進めることを、steps 回繰り返す。
     * 最後に進めた後は、is_last_waited が真なら、次の段階の待機に入るまで待つ。
     * 書き込みが止まっている間に条件変数で待つのは、閉じる処理だけである。waits_before には、close() の前の condvar_waits を渡す。
     *
     * 閉じる処理は、待ち始めの時刻を読んだ後に待機し、戻るたびに時刻を読む。時計を進める直前に読んだ時刻で、もう 1 回だけ
     * 同じ段階の待機に入ることがあるため、次の段階に入ったことは、進めた後の 2 回目の待機で判断する。
     * 待機に入ったことを確かめられなかった場合も、close() が戻るように時計を進め、false を返す。
     */
    bool pass_close_seconds(int64_t waits_before, int steps, bool is_last_waited)
    {
        int64_t target = waits_before + 1;
        bool waited = true;

        for (int i = 0; i < steps; i++)
        {
            waited = wait_until([this, target] { return condvar_waits.load() >= target; }) && waited;
            frozen_ns.fetch_add(1000 * kNanosecondsPerMillisecond);
            target = condvar_waits.load() + 2;
        }

        if (is_last_waited)
        {
            waited = wait_until([this, target] { return condvar_waits.load() >= target; }) && waited;
        }

        return waited;
    }

    bool recording()
    {
        potr_internal_trace_capture capture;
        return potr_internal_trace_recorder_get_capture(recorder, &capture) != 0;
    }

    potr_internal_trace_capture capture()
    {
        potr_internal_trace_capture value;
        potr_internal_trace_recorder_get_capture(recorder, &value);

        return value;
    }

    int count_logs(int level, const std::string &substring = "")
    {
        std::lock_guard<std::mutex> guard{state_mutex};
        return static_cast<int>(std::count_if(
            logs.begin(), logs.end(), [&](const logged &log)
            { return log.level == static_cast<int64_t>(level) && log.format.find(substring) != std::string::npos; }));
    }

    size_t log_count()
    {
        std::lock_guard<std::mutex> guard{state_mutex};
        return logs.size();
    }

    std::vector<size_t> write_lengths()
    {
        std::lock_guard<std::mutex> guard{state_mutex};
        return packet_write_lengths;
    }

    /* dir にある記録ファイルの名前を、名前の順 (作成の順) で返す。 */
    std::vector<std::string> files_in(const std::string &dir)
    {
        std::vector<std::string> names;

        for (const auto &item : std::filesystem::directory_iterator(dir))
        {
            names.push_back(item.path().filename().string());
        }

        std::sort(names.begin(), names.end());

        return names;
    }

    /* 記録ファイルを読み、先頭のブロックを確かめたうえで、記録を順に返す。壊れている場合は valid を false にする。 */
    std::vector<entry> read_file(const std::string &dir, const std::string &name, bool *valid = nullptr)
    {
        std::vector<entry> entries;
        std::ifstream in((std::filesystem::path(dir) / name).string(), std::ios::binary);
        std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        bool ok = data.size() >= 60U && le32(data.data()) == 0x0A0D0D0AU && le32(data.data() + 28) == 1U &&
                  le16(data.data() + 36) == 147U;
        size_t position = 60U;
        while (ok && position < data.size())
        {
            if (data.size() - position < 32U)
            {
                ok = false;
                break;
            }

            const uint8_t *block = data.data() + position;
            uint32_t block_size = le32(block + 4);
            if (le32(block) != 6U || block_size < 32U || block_size > data.size() - position ||
                le32(block + block_size - 4U) != block_size)
            {
                ok = false;
                break;
            }

            const uint8_t *header = block + 28;
            entry e = {};
            e.kind = header[1];
            if (e.kind == POTR_TRACE_FORMAT_KIND_PACKET)
            {
                e.original = le32(header + 24);
                e.saved = le32(header + 28);
                e.seq_num = le32(header + 92);
            }
            else
            {
                e.reason = header[4];
                e.dropped = le64(header + 48);
                e.discarded = le64(header + 56);
            }

            entries.push_back(e);
            position += block_size;
        }

        if (valid != nullptr)
        {
            *valid = ok;
        }

        return entries;
    }

    /* dir にある記録ファイルが 1 個であることを確かめて、その記録を返す。 */
    std::vector<entry> read_only_file(const std::string &dir)
    {
        std::vector<std::string> names = files_in(dir);
        EXPECT_EQ(1U, names.size());
        bool valid = false;
        std::vector<entry> entries = names.empty() ? std::vector<entry>() : read_file(dir, names[0], &valid);
        EXPECT_TRUE(valid);

        return entries;
    }

    static std::vector<uint32_t> packet_seqs(const std::vector<entry> &entries)
    {
        std::vector<uint32_t> seqs;

        for (const entry &e : entries)
        {
            if (e.kind == POTR_TRACE_FORMAT_KIND_PACKET)
            {
                seqs.push_back(e.seq_num);
            }
        }

        return seqs;
    }

    static std::vector<entry> summaries(const std::vector<entry> &entries)
    {
        std::vector<entry> result;

        for (const entry &e : entries)
        {
            if (e.kind == POTR_TRACE_FORMAT_KIND_SUMMARY)
            {
                result.push_back(e);
            }
        }

        return result;
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_internal_trace_recorder *recorder = nullptr;
    const potr_internal_trace_request_resource_ops *resource_ops = nullptr;
    std::filesystem::path root;
    std::string trace_path;
    std::string out_dir;
    std::string out2_dir;
    std::vector<uint8_t> body;

    std::mutex state_mutex;
    std::condition_variable gate_cv;
    std::vector<size_t> packet_write_lengths;
    std::vector<logged> logs;
    std::string space_path;                                /* 最後に空き容量を調べたパス */
    std::atomic<uint64_t> available_space{1099511627776U}; /* 使える空き容量 (既定は 1 TiB) */

    /* 以下は、-Wpadded の詰め物を避けるため、すべて 8 バイトの値で持つ。0 以外を真とする。 */
    std::atomic<int64_t> frozen{0};
    std::atomic<int64_t> frozen_ns{0};
    std::atomic<int64_t> offset_ns{0};
    std::atomic<int64_t> now_calls{0};
    std::atomic<int64_t> config_opens{0};
    std::atomic<int64_t> fail_config_open{0};
    std::atomic<int64_t> create_calls{0};
    std::atomic<int64_t> create_flags{0};
    std::atomic<int64_t> fail_create{0};
    std::atomic<int64_t> fail_packet_writes{0};
    std::atomic<int64_t> space_calls{0};
    std::atomic<int64_t> fail_space{0};
    std::atomic<int64_t> blocked_writes{0};
    std::atomic<int64_t> holding_creates{0};
    std::atomic<int64_t> fail_holding_create{0};
    std::atomic<int64_t> joins_done{0};
    std::atomic<int64_t> detaches{0};
    std::atomic<int64_t> condvar_disposes{0};
    size_t config_size = 4096;             /* 次に書く専用ファイルの大きさ [byte] */
    std::atomic<int64_t> condvar_waits{0}; /* 条件変数で待った回数 */
    int64_t gate_closed = 0;
    int64_t gate_passes = 0; /* gate_closed の間に、進めてよい書き込みの残りの回数 */
};
} // namespace

// 引数に誤りがある場合に recorder を作成せず、NULL の recorder を渡した各関数が何もしないことを確認する。
TEST_F(TraceRecorderTest, InvalidArgumentAndNullRecorder)
{
    // Arrange
    potr_internal_trace_recorder *out = reinterpret_cast<potr_internal_trace_recorder *>(this);
    potr_internal_trace_capture value;
    potr_internal_trace_record rec = {};

    // Pre-Assert

    // Act
    // [手順] - trace_path に nullptr を指定して potr_internal_trace_recorder_create() を呼び出す。
    int ret_null = potr_internal_trace_recorder_create(nullptr, kServiceId, POTR_TYPE_UNICAST, nullptr, &out);
    potr_internal_trace_recorder *out_after_null = out;

    // [手順] - trace_path に空文字列を指定して potr_internal_trace_recorder_create() を呼び出す。
    int ret_empty = potr_internal_trace_recorder_create("", kServiceId, POTR_TYPE_UNICAST, nullptr, &out);

    // [手順] - recorder_out に nullptr を指定して potr_internal_trace_recorder_create() を呼び出す。
    int ret_null_out =
        potr_internal_trace_recorder_create(trace_path.c_str(), kServiceId, POTR_TYPE_UNICAST, nullptr, nullptr);

    // [手順] - recorder に nullptr を指定して、記録、取得、確認、起床、閉じる操作の開始、閉じる操作の各関数を呼び出す。
    potr_internal_trace_recorder_record(nullptr, &rec);
    int capture_ret = potr_internal_trace_recorder_get_capture(nullptr, &value);
    int suppressing = potr_internal_trace_recorder_is_suppressing(nullptr);
    int accepting = potr_internal_trace_recorder_is_recording(nullptr);
    void *resource = potr_internal_trace_recorder_take_request_resource(nullptr);
    potr_internal_trace_recorder_poll(nullptr);
    potr_internal_trace_recorder_wake(nullptr);
    potr_internal_trace_recorder_begin_close(nullptr);
    potr_internal_trace_recorder_close(nullptr);

    // Assert
    // [確認_異常系] - trace_path が nullptr の場合に POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, ret_null);
    EXPECT_EQ(nullptr, out_after_null); // [確認_異常系] - 失敗時に *recorder_out が nullptr になること。

    // [確認_異常系] - trace_path が空文字列の場合に POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, ret_empty);

    // [確認_異常系] - recorder_out が nullptr の場合に POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, ret_null_out);
    EXPECT_EQ(0, capture_ret);     // [確認_正常系] - recorder が nullptr の場合に、設定の取得が 0 を返すこと。
    EXPECT_EQ(0, value.recording); // [確認_正常系] - recorder が nullptr の場合に、recording が 0 であること。
    EXPECT_EQ(0, suppressing);     // [確認_正常系] - recorder が nullptr の場合に、抑制の状態が 0 であること。
    EXPECT_EQ(0, accepting);       // [確認_正常系] - recorder が nullptr の場合に、受付の状態が 0 であること。
    EXPECT_EQ(nullptr, resource);  // [確認_正常系] - recorder が nullptr の場合に、受け取る資源がないこと。
}

// 専用ファイルがない場合に、記録せず、記録ファイルを作成せず、診断出力にも残さないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-009; uuid=ca651e9c-340d-429c-8431-37e691289ee0
// potr-req: id=POTR-TRACE-FUNC-037; uuid=5cf65319-021d-4ddf-bb94-fc6214617ae7
TEST_F(TraceRecorderTest, NoConfigFile_DoesNotRecord)
{
    // Arrange

    // Pre-Assert

    // Act
    int ret = create(); // [手順] - 専用ファイルがない状態で potr_internal_trace_recorder_create() を呼び出す。
    bool recording_now = recording();
    record(1U, 100U); // [手順] - 記録を 1 件渡す。
    close();          // [手順] - potr_internal_trace_recorder_close() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_OK, ret);                 // [確認_正常系] - 戻り値が POTR_OK であること。
    EXPECT_FALSE(recording_now);             // [確認_正常系] - 記録を受け付けていないこと。
    EXPECT_EQ(0U, files_in(out_dir).size()); // [確認_正常系] - 記録ファイルを作成していないこと。
    EXPECT_EQ(0, create_calls.load());       // [確認_正常系] - 記録ファイルの作成を試みていないこと。
    EXPECT_EQ(0U, log_count());              // [確認_正常系] - 診断出力へ何も残していないこと。
}

// 記録を有効にする専用ファイルがある場合に、記録の投入から pcapng の記録ファイルへの出力までが行われ、
// 期限の前に書き終えた close がスレッドの終了を待って戻ることを確認する。
// potr-req: id=POTR-TRACE-FUNC-063; uuid=92a94f44-7477-4a21-954f-226623e36ff0
// potr-req: id=POTR-TRACE-FUNC-071; uuid=6a81c298-d629-457e-b6ee-9e4a85c30132
// potr-req: id=POTR-TRACE-COMP-002; uuid=7b508806-2418-4b2d-8010-2f31135bf5f0
TEST_F(TraceRecorderTest, RecordToFile_EndToEndAndCloseJoins)
{
    // Arrange
    write_config(out_dir); // [状態] - 記録を有効にし、詳細度を全文とする専用ファイルを作成する。

    // [状態] - 単調時計を 500 秒で止め、close() の期限が過ぎないようにする。
    frozen_ns.store(500 * kNanosecondsPerSecond);
    frozen.store(1);

    // Pre-Assert

    // Act
    int ret = create(); // [手順] - potr_internal_trace_recorder_create() を呼び出す。
    bool recording_after_create = recording();
    size_t files_after_create = files_in(out_dir).size();
    record(1U, 10U); // [手順] - 本文 10、0、1000 バイトの記録を、通番 1、2、3 として渡す。
    record(2U, 0U);
    record(3U, 1000U);
    close(); // [手順] - potr_internal_trace_recorder_close() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_OK, ret);             // [確認_正常系] - 戻り値が POTR_OK であること。
    EXPECT_TRUE(recording_after_create); // [確認_正常系] - 作成の直後から、記録を受け付けていること。
    EXPECT_EQ(1U, files_after_create);   // [確認_正常系] - 作成の時点で、記録ファイルを 1 個作成していること。

    // [確認_正常系] - 記録ファイルを、新規作成のみ、所有者だけの権限、書き込みの指定で作成していること。
    EXPECT_EQ(CPLAT_FILE_OPEN_CREATE | CPLAT_FILE_OPEN_CREATE_NEW | CPLAT_FILE_OPEN_OWNER_ONLY | CPLAT_FILE_OPEN_WRITE,
              create_flags.load());
    std::vector<entry> entries = read_only_file(out_dir);
    ASSERT_EQ(4U, entries.size()); // [確認_正常系] - 記録ファイルに、パケットの記録 3 件と集計 1 件があること。

    // [確認_正常系] - パケットの記録が、渡した順 (通番 1、2、3) で並んでいること。
    EXPECT_EQ((std::vector<uint32_t>{1U, 2U, 3U}), packet_seqs(entries));
    EXPECT_EQ(10U, entries[0].saved);   // [確認_正常系] - 1 件目の保存した本文の長さが 10 であること。
    EXPECT_EQ(0U, entries[1].saved);    // [確認_正常系] - 2 件目の保存した本文の長さが 0 であること。
    EXPECT_EQ(1000U, entries[2].saved); // [確認_正常系] - 3 件目の保存した本文の長さが 1000 であること。

    // [確認_正常系] - 末尾の集計の理由が、受付済みの記録を書き終えたこと (CLOSED) であること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_CLOSED, entries[3].reason);
    EXPECT_EQ(0U, entries[3].dropped);   // [確認_正常系] - 集計の欠落した件数が 0 であること。
    EXPECT_EQ(0U, entries[3].discarded); // [確認_正常系] - 集計の捨てた件数が 0 であること。

    // [確認_正常系] - close() がスレッドの終了を待っていること (cplat_thread_join() が 1 回)。
    EXPECT_EQ(1, joins_done.load());
    EXPECT_EQ(0, holding_creates.load()); // [確認_正常系] - ライブラリへの参照を保持するスレッドを作成していないこと。
    EXPECT_EQ(0, detaches.load());        // [確認_正常系] - スレッドを切り離していないこと。

    // [確認_正常系] - 記録の開始を INFO で診断出力に残していること。
    EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_INFO, "recording started"));
    EXPECT_EQ(0, count_logs(CPLAT_TRACE_LEVEL_ERROR)); // [確認_正常系] - ERROR の診断出力がないこと。
}

// 先頭 N バイトの詳細度で、N の直前、一致、直後の長さの本文を、本文の長さと N の小さい方だけ保存し、元の長さと区別することを確認する。
// potr-req: id=POTR-TRACE-FUNC-031; uuid=01c22b9d-1317-47f3-a487-57fe822ee207
// potr-req: id=POTR-TRACE-FUNC-032; uuid=5560ac2e-da17-4a72-bccd-427968babc17
TEST_F(TraceRecorderTest, HeadN_SavesUpToLimitAtBoundaries)
{
    // Arrange
    // [状態] - N を 1 (下限)、16、65411 (1 個のパケットで送れる本文の上限) とする 3 通りの設定を用意する。
    const uint32_t heads[] = {1U, 16U, 65411U};
    std::vector<std::vector<entry>> files;

    // Pre-Assert

    // Act
    // [手順] - 設定ごとに、本文が N − 1、N、N + 1 バイトの記録を渡して閉じ、記録ファイルを読む。(ループ 3 回)
    for (uint32_t head : heads)
    {
        std::string dir = (root / ("head_" + std::to_string(head))).generic_string();
        std::filesystem::create_directories(dir);
        write_config(dir, R"("verbosity": "head_n", "head_bytes": )" + std::to_string(head));

        // [状態確認] - potr_internal_trace_recorder_create() の戻り値が POTR_OK であること。(確認 3 回)
        ASSERT_EQ(POTR_OK, create());
        record(1U, head - 1U);
        record(2U, head);
        record(3U, head + 1U);
        close();
        files.push_back(read_only_file(dir));
    }

    // Assert
    for (size_t i = 0U; i < files.size(); i++)
    {
        SCOPED_TRACE(heads[i]);
        ASSERT_EQ(4U, files[i].size()); // [確認_正常系] - パケットの記録 3 件と集計 1 件があること。(確認 3 回)

        // [確認_正常系] - N − 1 バイトの本文は、すべて保存すること。(確認 3 回)
        EXPECT_EQ(heads[i] - 1U, files[i][0].saved);
        EXPECT_EQ(heads[i] - 1U, files[i][0].original); // [確認_正常系] - 元の長さが N − 1 であること。(確認 3 回)
        EXPECT_EQ(heads[i], files[i][1].saved);    // [確認_正常系] - N バイトの本文は、すべて保存すること。(確認 3 回)
        EXPECT_EQ(heads[i], files[i][1].original); // [確認_正常系] - 元の長さが N であること。(確認 3 回)

        // [確認_正常系] - N + 1 バイトの本文は、先頭の N バイトだけを保存すること。(確認 3 回)
        EXPECT_EQ(heads[i], files[i][2].saved);
        EXPECT_EQ(heads[i] + 1U, files[i][2].original); // [確認_正常系] - 元の長さが N + 1 であること。(確認 3 回)
    }
}

// 詳細度と、本文の保存を許可する種別に従って、保存する本文の長さを決めることを確認する。
// potr-req: id=POTR-TRACE-FUNC-007; uuid=f9171533-9635-4bc8-866e-08c864c71356
TEST_F(TraceRecorderTest, Record_AppliesVerbosityAndAllowedBodyTypes)
{
    // Arrange
    // [状態] - 詳細度を先頭 16 バイト、本文の保存を許可する種別を PING だけとする専用ファイルを作成する。
    write_config(out_dir,
                 R"("verbosity": "head_n", "head_bytes": 16, "allow_body_types": ["PING"], "plaintext": true)");

    // [状態] - recorder を作成する。
    // [状態確認] - potr_internal_trace_recorder_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, create());

    // Pre-Assert

    // Act
    potr_internal_trace_capture value = capture(); // [手順] - potr_internal_trace_recorder_get_capture() を呼び出す。
    record(1U, 100U, POTR_TRACE_BODY_KIND_DATA);   // [手順] - DATA、本文 100 バイトの記録を渡す。
    record(2U, 8U, POTR_TRACE_BODY_KIND_DATA);     // [手順] - DATA、本文 8 バイトの記録を渡す。
    record(3U, 100U, POTR_TRACE_BODY_KIND_PING);   // [手順] - PING、本文 100 バイトの記録を渡す。
    record(4U, 100U, POTR_TRACE_BODY_KIND_REPORT); // [手順] - REPORT、本文 100 バイトの記録を渡す。
    record(5U, 100U, POTR_TRACE_BODY_KIND_NONE);   // [手順] - 本文を残さない種別、本文 100 バイトの記録を渡す。
    close();

    // Assert
    EXPECT_EQ(1, value.recording);                           // [確認_正常系] - recording が 1 であること。
    EXPECT_EQ(POTR_TRACE_VERBOSITY_HEAD_N, value.verbosity); // [確認_正常系] - 詳細度が先頭 N バイトであること。
    EXPECT_EQ(16U, value.head_size); // [確認_正常系] - 先頭から保存するバイト数が 16 であること。

    // [確認_正常系] - 許可する種別が PING だけであること。
    EXPECT_EQ(static_cast<uint32_t>(POTR_TRACE_BODY_PING), value.allow_body_types);
    EXPECT_EQ(1, value.plaintext); // [確認_正常系] - 平文で記録する指定が 1 であること。
    std::vector<entry> entries = read_only_file(out_dir);
    ASSERT_EQ(6U, entries.size());        // [確認_正常系] - パケットの記録 5 件と集計 1 件があること。
    EXPECT_EQ(16U, entries[0].saved);     // [確認_正常系] - DATA 100 バイトは、先頭 16 バイトを保存していること。
    EXPECT_EQ(100U, entries[0].original); // [確認_正常系] - DATA 100 バイトの元の本文の長さが 100 であること。
    EXPECT_EQ(8U, entries[1].saved);      // [確認_正常系] - DATA 8 バイトは、8 バイトを保存していること。
    EXPECT_EQ(16U, entries[2].saved);     // [確認_正常系] - 許可した PING は、先頭 16 バイトを保存していること。
    EXPECT_EQ(0U, entries[3].saved);      // [確認_正常系] - 許可していない REPORT は、本文を保存していないこと。
    EXPECT_EQ(0U, entries[4].saved);      // [確認_正常系] - 本文を残さない種別は、本文を保存していないこと。
}

// サービスを開く時点で専用ファイルを解析できない場合に、作成を成功させ、記録を始めず、理由を診断出力に 1 回残すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-010; uuid=66581f4e-a0d8-4024-87ab-4a5f975a6c42
// potr-req: id=POTR-TRACE-QUAL-006; uuid=b9a5dcfe-4ea3-4cc2-9ed9-9e316a8b5cc7
TEST_F(TraceRecorderTest, InvalidConfigAtOpen_SucceedsWithoutRecording)
{
    // Arrange
    {
        std::ofstream out(trace_path, std::ios::binary); // [状態] - JSON として解析できない専用ファイルを作成する。
        out << "{ broken";
    }

    // Pre-Assert

    // Act
    int ret = create(); // [手順] - potr_internal_trace_recorder_create() を呼び出す。
    bool recording_now = recording();
    int errors_after_create = count_logs(CPLAT_TRACE_LEVEL_ERROR);
    advance(1000); // [手順] - 単調時計を 1 秒ずつ 2 回進め、専用ファイルを 2 回確かめさせる。

    // [状態確認] - 専用ファイルを 2 回目に開くこと。
    ASSERT_TRUE(wait_until([this] { return config_opens.load() >= 2; }));
    advance(1000);

    // [状態確認] - 専用ファイルを 3 回目に開くこと。
    ASSERT_TRUE(wait_until([this] { return config_opens.load() >= 3; }));
    close();

    // Assert
    EXPECT_EQ(POTR_OK, ret);           // [確認_正常系] - 戻り値が POTR_OK であること。
    EXPECT_FALSE(recording_now);       // [確認_異常系] - 記録を受け付けていないこと。
    EXPECT_EQ(1, errors_after_create); // [確認_異常系] - 作成の時点で、ERROR の診断出力が 1 件であること。

    // [確認_異常系] - 同じ内容の間は、ERROR の診断出力が 1 件のままであること。
    EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_ERROR));
    EXPECT_EQ(0U, files_in(out_dir).size()); // [確認_異常系] - 記録ファイルを作成していないこと。
}

// 記録ファイルを所有者だけの権限で作成できない場合に、記録を始めず、理由を診断出力に残すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-064; uuid=847d085d-906c-45e3-b9a1-b6580a23430f
TEST_F(TraceRecorderTest, FileCreationFailure_DoesNotStartRecording)
{
    // Arrange
    write_config(out_dir); // [状態] - 記録を有効にする専用ファイルを作成する。

    // [状態] - 記録ファイルの作成 (cplat_file_open()) が、ファイルを作成せずに CPLAT_ERR_UNSUPPORTED を返すようにする。
    fail_create.store(1);

    // Pre-Assert

    // Act
    int ret = create(); // [手順] - potr_internal_trace_recorder_create() を呼び出す。
    bool recording_now = recording();
    record(1U, 10U); // [手順] - 記録を 1 件渡す。
    close();

    // Assert
    EXPECT_EQ(POTR_OK, ret);     // [確認_正常系] - 戻り値が POTR_OK であること (サービスを開くことは成功させる)。
    EXPECT_FALSE(recording_now); // [確認_異常系] - 記録を受け付けていないこと。
    EXPECT_EQ(0U, files_in(out_dir).size()); // [確認_異常系] - 保存先に記録ファイルがないこと。

    // [確認_異常系] - 記録を始めない理由を ERROR で診断出力に残していること。
    EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_ERROR, "recording is not started; cannot create a trace file"));
}

// 相手への要求に使う資源を確保できない場合に、記録を始めず、理由を診断出力に残すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-051; uuid=4c230d77-e677-48e1-83a3-6865a0122668
TEST_F(TraceRecorderTest, RequestResource_AllocationFailureDoesNotStartRecording)
{
    // Arrange
    write_config(out_dir); // [状態] - 記録を有効にする専用ファイルを作成する。
    resource_ops = &kFakeResourceOps;
    resource_fail.store(1); // [状態] - 相手への要求に使う資源の確保を失敗させる。

    // Pre-Assert

    // Act
    int ret = create(); // [手順] - potr_internal_trace_recorder_create() を呼び出す。
    bool recording_now = recording();
    int accepting = potr_internal_trace_recorder_is_recording(recorder);
    void *resource = potr_internal_trace_recorder_take_request_resource(recorder);
    record(1U, 10U); // [手順] - 記録を 1 件渡す。
    close();

    // Assert
    EXPECT_EQ(POTR_OK, ret);      // [確認_正常系] - 戻り値が POTR_OK であること (サービスを開くことは成功させる)。
    EXPECT_FALSE(recording_now);  // [確認_異常系] - 記録を受け付けていないこと。
    EXPECT_EQ(0, accepting);      // [確認_異常系] - 受付の状態が 0 であること。
    EXPECT_EQ(nullptr, resource); // [確認_異常系] - 受け取る資源がないこと。
    EXPECT_EQ(0U, files_in(out_dir).size()); // [確認_異常系] - 保存先に記録ファイルがないこと。

    // [確認_異常系] - 記録を始めない理由を ERROR で診断出力に残していること。
    EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_ERROR, "recording is not started; cannot allocate the resource"));
}

// 相手への要求に使う資源を、記録を始めるたびに用意して 1 回だけ渡し、受け取られなかった資源は記録を止めるときに解放することを確認する。
// potr-req: id=POTR-TRACE-FUNC-050; uuid=0bbe8429-bcee-4fdd-a9db-a3a9bdf32b7d
TEST_F(TraceRecorderTest, RequestResource_OfferedPerRecordingAndReleasedWhenUntaken)
{
    // Arrange
    write_config(out_dir); // [状態] - 記録を有効にする専用ファイルを作成する。
    resource_ops = &kFakeResourceOps;

    // [状態] - 資源を用意する構成で recorder を作成し、記録を始める。
    // [状態確認] - potr_internal_trace_recorder_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, create());

    // Pre-Assert
    ASSERT_EQ(1, resource_created.load()); // [Pre-Assert確認_正常系] - 記録を始める前に、資源を 1 個確保していること。

    // Act
    // [手順] - 資源を 2 回受け取る。
    void *first = potr_internal_trace_recorder_take_request_resource(recorder);
    void *second = potr_internal_trace_recorder_take_request_resource(recorder);
    write_config(out_dir, "", false); // [手順] - 記録を無効にし、受付が止まるまで待つ。
    advance(1000);
    bool stopped = wait_until([this] { return count_logs(CPLAT_TRACE_LEVEL_INFO, "recording stopped") == 1; });
    int64_t destroyed_after_taken = resource_destroyed.load();
    write_config(out_dir); // [手順] - 記録を有効に戻し、受付が始まるまで待つ。
    advance(1000);
    bool restarted = wait_until([this] { return recording(); });
    int64_t created_after_restart = resource_created.load();
    write_config(out_dir, "", false); // [手順] - 資源を受け取らないまま、記録を無効にする。
    advance(1000);
    bool stopped_again = wait_until([this] { return count_logs(CPLAT_TRACE_LEVEL_INFO, "recording stopped") == 2; });
    int64_t destroyed_after_untaken = resource_destroyed.load();
    void *after_stop = potr_internal_trace_recorder_take_request_resource(recorder);
    write_config(out_dir); // [手順] - 記録を有効に戻し、資源を受け取らないまま recorder を閉じる。
    advance(1000);
    bool started_last = wait_until([this] { return recording(); });
    close();

    // Assert
    ASSERT_NE(nullptr, first);             // [確認_正常系] - 用意した資源を受け取れること。
    EXPECT_EQ(nullptr, second);            // [確認_正常系] - 受け取った後は、資源がないこと。
    EXPECT_TRUE(stopped);                  // [確認_正常系] - 記録が止まること。
    EXPECT_EQ(0, destroyed_after_taken);   // [確認_正常系] - 受け取られた資源を、recorder が解放しないこと。
    EXPECT_TRUE(restarted);                // [確認_正常系] - 記録が再び始まること。
    EXPECT_EQ(2, created_after_restart);   // [確認_正常系] - 再び始めるときに、新しい資源を用意すること。
    EXPECT_TRUE(stopped_again);            // [確認_正常系] - 記録が再び止まること。
    EXPECT_EQ(1, destroyed_after_untaken); // [確認_正常系] - 受け取られなかった資源を、記録を止めるときに解放すること。
    EXPECT_EQ(nullptr, after_stop);        // [確認_正常系] - 記録が止まった後は、資源がないこと。
    EXPECT_TRUE(started_last);             // [確認_正常系] - 3 回目の記録が始まること。
    EXPECT_EQ(3, resource_created.load()); // [確認_正常系] - 3 回目の記録でも資源を用意すること。
    EXPECT_EQ(2, resource_destroyed.load()); // [確認_正常系] - 受け取られなかった資源を、閉じるときに解放すること。

    // Cleanup
    destroy_fake_resource(first);
}

// 専用ファイルを、サービスを開くときに読み、以後は単調時計で 1 秒ごとに確かめることを確認する。
// potr-req: id=POTR-TRACE-FUNC-005; uuid=e8a136e1-a492-45e7-b1fe-addfda7ee298
TEST_F(TraceRecorderTest, ConfigFile_CheckedEverySecond)
{
    // Arrange
    frozen_ns.store(500 * kNanosecondsPerSecond); // [状態] - 単調時計を 500 秒で止める。
    frozen.store(1);
    write_config(out_dir, "", false); // [状態] - 記録を無効とする専用ファイルを作成する。

    // [状態] - recorder を作成する。
    // [状態確認] - potr_internal_trace_recorder_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, create());

    // Pre-Assert
    ASSERT_EQ(1, config_opens.load()); // [Pre-Assert確認_正常系] - 作成の時点で、専用ファイルを 1 回開いていること。

    // Act
    // [手順] - 単調時計を 999 [ms] 進めてスレッドを起こし、スレッドが時刻を読み直すまで待つ。
    frozen_ns.fetch_add(999 * kNanosecondsPerMillisecond);
    int64_t calls = now_calls.load();
    potr_internal_trace_recorder_wake(recorder);
    ASSERT_TRUE(wait_until([&] { return now_calls.load() > calls; })); // [状態確認] - スレッドが時刻を読み直すこと。
    int64_t opens_at_999 = config_opens.load();

    // [手順] - 単調時計をさらに 1 [ms] 進めてスレッドを起こし、専用ファイルを開くまで待つ。
    frozen_ns.fetch_add(1 * kNanosecondsPerMillisecond);
    potr_internal_trace_recorder_wake(recorder);
    bool checked_at_1000 = wait_until([this] { return config_opens.load() >= 2; });

    // [手順] - 単調時計をさらに 999 [ms] 進めてスレッドを起こし、スレッドが時刻を読み直すまで待つ。
    frozen_ns.fetch_add(999 * kNanosecondsPerMillisecond);
    calls = now_calls.load();
    potr_internal_trace_recorder_wake(recorder);
    ASSERT_TRUE(wait_until([&] { return now_calls.load() > calls; })); // [状態確認] - スレッドが時刻を読み直すこと。
    int64_t opens_at_1999 = config_opens.load();

    // [手順] - 単調時計をさらに 1 [ms] 進めてスレッドを起こし、専用ファイルを開くまで待つ。
    frozen_ns.fetch_add(1 * kNanosecondsPerMillisecond);
    potr_internal_trace_recorder_wake(recorder);
    bool checked_at_2000 = wait_until([this] { return config_opens.load() >= 3; });
    frozen.store(0);
    close();

    // Assert
    EXPECT_EQ(1, opens_at_999);   // [確認_正常系] - 999 [ms] では、専用ファイルを確かめていないこと。
    EXPECT_TRUE(checked_at_1000); // [確認_正常系] - 1000 [ms] で、専用ファイルを確かめること。
    EXPECT_EQ(2, opens_at_1999);  // [確認_正常系] - 1999 [ms] では、2 回目から増えていないこと。
    EXPECT_TRUE(checked_at_2000); // [確認_正常系] - 2000 [ms] で、専用ファイルを確かめること。
}

// 実行中に専用ファイルを作成すると記録を始め、無効にすると、受付済みの記録を書き出してからファイルを閉じることを確認する。
// potr-req: id=POTR-TRACE-FUNC-009; uuid=ca651e9c-340d-429c-8431-37e691289ee0
// potr-req: id=POTR-TRACE-FUNC-015; uuid=ae6ffc51-7304-48a1-a8d3-a13f03a53bb6
// potr-req: id=POTR-TRACE-FUNC-070; uuid=a73ee268-26f2-4ceb-99fb-7ad283bd5ed4
TEST_F(TraceRecorderTest, EnableAtRuntimeAndDisable_DrainsBeforeClosingFile)
{
    // Arrange
    // [状態] - 専用ファイルがない状態で recorder を作成する。
    // [状態確認] - potr_internal_trace_recorder_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, create());

    // Pre-Assert
    ASSERT_FALSE(recording()); // [Pre-Assert確認_正常系] - 記録を受け付けていないこと。

    // Act
    write_config(out_dir); // [手順] - 記録を有効にする専用ファイルを作成し、単調時計を 1 秒進める。
    advance(1000);
    bool started = wait_until([this] { return recording(); });
    close_gate();    // [手順] - パケットの記録の書き込みを止める。
    record(1U, 10U); // [手順] - 通番 1 の記録を渡し、その書き込みが止まるまで待つ。

    // [状態確認] - 通番 1 の記録の書き込みが止まること。
    ASSERT_TRUE(wait_until([this] { return blocked_writes.load() == 1; }));
    record(2U, 10U); // [手順] - 通番 2、3 の記録を渡す (未出力のまま保持される)。
    record(3U, 10U);
    write_config(out_dir, R"("verbosity": "full")",
                 false); // [手順] - enabled を false に書き換え、単調時計を 1 秒進める。
    advance(1000);
    open_gate(); // [手順] - 書き込みを再開させる。
    bool stopped = wait_until([this] { return !recording(); });

    // [手順] - 記録の停止が診断出力に残るまで待つ (ファイルを閉じた後に残る)。
    bool closed = wait_until([this] { return count_logs(CPLAT_TRACE_LEVEL_INFO, "recording stopped") == 1; });
    std::vector<entry> entries = read_only_file(out_dir);
    record(4U, 10U); // [手順] - 無効にした後に、通番 4 の記録を渡す。
    close();

    // Assert
    EXPECT_TRUE(started); // [確認_正常系] - 専用ファイルの作成の後に、記録を受け付けること。
    EXPECT_TRUE(stopped); // [確認_正常系] - 無効にした後に、記録を受け付けなくなること。
    EXPECT_TRUE(closed);  // [確認_正常系] - 記録の停止を INFO で診断出力に残すこと。

    // [確認_正常系] - close() の前の時点で、記録ファイルにパケットの記録 3 件と集計 1 件があること。
    ASSERT_EQ(4U, entries.size());

    // [確認_正常系] - 受付済みの通番 1、2、3 を、順に書き出していること。
    EXPECT_EQ((std::vector<uint32_t>{1U, 2U, 3U}), packet_seqs(entries));

    // [確認_正常系] - 末尾の集計の理由が、記録の無効化 (DISABLED) であること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_DISABLED, entries[3].reason);

    // [確認_正常系] - close() の後も記録ファイルの内容が変わらず、通番 4 の記録がないこと。
    EXPECT_EQ(4U, read_only_file(out_dir).size());
}

// 保存先を変更した場合に、変更の前に受け付けた記録を前のファイルへ、変更の後に受け付けた記録を新しいファイルへ書くことを確認する。
// potr-req: id=POTR-TRACE-FUNC-067; uuid=5c379615-62a4-4947-a279-74d270853c8b
// potr-req: id=POTR-TRACE-FUNC-007; uuid=f9171533-9635-4bc8-866e-08c864c71356
TEST_F(TraceRecorderTest, OutputDirChange_SplitsRecordsAtAcceptance)
{
    // Arrange
    write_config(out_dir); // [状態] - 保存先を out、詳細度を全文とする専用ファイルを作成する。

    // [状態] - recorder を作成する。
    // [状態確認] - potr_internal_trace_recorder_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, create());
    close_gate();    // [状態] - パケットの記録の書き込みを止める。
    record(1U, 10U); // [状態] - 通番 1 の記録を渡し、その書き込みが止まるまで待つ。

    // [状態確認] - 通番 1 の記録の書き込みが止まること。
    ASSERT_TRUE(wait_until([this] { return blocked_writes.load() == 1; }));
    record(2U, 10U); // [状態] - 通番 2 の記録を渡す (未出力のまま保持される)。

    // Pre-Assert

    // Act
    // [手順] - 保存先を out2、詳細度をメタデータだけに書き換え、単調時計を 1 秒進めて、書き込みを再開させる。
    write_config(out2_dir, R"("verbosity": "metadata")");
    advance(1000);
    open_gate();

    // [手順] - 変更が反映される (詳細度がメタデータだけになる) まで待つ。
    bool applied = wait_until([this] { return capture().verbosity == POTR_TRACE_VERBOSITY_METADATA; });
    record(3U, 10U); // [手順] - 通番 3 の記録を渡す。
    close();

    // Assert
    EXPECT_TRUE(applied); // [確認_正常系] - 実行中の変更が反映されること。
    std::vector<entry> old_entries = read_only_file(out_dir);
    std::vector<entry> new_entries = read_only_file(out2_dir);

    // [確認_正常系] - 前の保存先のファイルに、変更の前に受け付けた通番 1、2 があること。
    EXPECT_EQ((std::vector<uint32_t>{1U, 2U}), packet_seqs(old_entries));

    // [確認_正常系] - 新しい保存先のファイルに、変更の後に受け付けた通番 3 だけがあること。
    EXPECT_EQ((std::vector<uint32_t>{3U}), packet_seqs(new_entries));

    // [確認_正常系] - 新しい保存先のファイルに、パケットの記録 1 件と集計 1 件があること。
    ASSERT_EQ(2U, new_entries.size());
    EXPECT_EQ(0U, new_entries[0].saved);  // [確認_正常系] - 変更の後の記録は、新しい詳細度 (本文なし) であること。
    EXPECT_EQ(10U, old_entries[0].saved); // [確認_正常系] - 変更の前の記録は、前の詳細度 (全文) であること。
}

// 容量の上限で世代を切り替え、保存世代数を超えた最古の世代を削除することを確認する。
// potr-req: id=POTR-TRACE-FUNC-065; uuid=87c76dbd-caf3-4a2e-b6e2-3e9f0f4e361b
// potr-req: id=POTR-TRACE-FUNC-066; uuid=99e07fe8-7a0a-4d39-9e9f-7427744466a4
TEST_F(TraceRecorderTest, Rotation_BySizeLimitAndGenerations)
{
    // Arrange
    // [状態] - ファイル 1 個の容量を 1 MiB、保存世代数を 2 とする専用ファイルを作成する。
    write_config(out_dir, R"("verbosity": "full", "file_size_limit": 1048576, "generations": 2)");

    // [状態] - recorder を作成する。
    // [状態確認] - potr_internal_trace_recorder_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, create());

    // Pre-Assert

    // Act
    for (uint32_t i = 1U; i <= 40U; i++)
    {
        record(i, 60000U); // [手順] - 本文 60000 バイト (1 件 60144 バイト) の記録を、通番 1 から 40 まで渡す。
    }

    close();

    // Assert
    std::vector<std::string> names = files_in(out_dir);
    ASSERT_EQ(2U, names.size()); // [確認_正常系] - 記録ファイルが 2 個 (保存世代数) であること。

    // [確認_正常系] - 古いほうのファイルが連番 0002 であること。(最古の 0001 を削除したことの確認)
    EXPECT_THAT(names[0], EndsWith("-0002.pcapng"));
    EXPECT_THAT(names[1], EndsWith("-0003.pcapng")); // [確認_正常系] - 新しいほうのファイルが連番 0003 であること。
    bool valid2 = false;
    bool valid3 = false;
    std::vector<uint32_t> seqs2 = packet_seqs(read_file(out_dir, names[0], &valid2));
    std::vector<uint32_t> seqs3 = packet_seqs(read_file(out_dir, names[1], &valid3));
    EXPECT_TRUE(valid2);           // [確認_正常系] - 0002 のファイルが、最後まで読み出せること。
    EXPECT_TRUE(valid3);           // [確認_正常系] - 0003 のファイルが、最後まで読み出せること。
    ASSERT_EQ(17U, seqs2.size());  // [確認_正常系] - 0002 のファイルに、1 MiB に収まる 17 件があること。
    EXPECT_EQ(18U, seqs2.front()); // [確認_正常系] - 0002 のファイルの最初の通番が 18 であること。
    EXPECT_EQ(34U, seqs2.back());  // [確認_正常系] - 0002 のファイルの最後の通番が 34 であること。
    ASSERT_EQ(6U, seqs3.size());   // [確認_正常系] - 0003 のファイルに、残りの 6 件があること。
    EXPECT_EQ(35U, seqs3.front()); // [確認_正常系] - 0003 のファイルの最初の通番が 35 であること。
    EXPECT_EQ(40U, seqs3.back());  // [確認_正常系] - 0003 のファイルの最後の通番が 40 であること。

    // [確認_正常系] - 0002 のファイルの長さが、容量の上限 1 MiB 以下であること。
    EXPECT_LE(std::filesystem::file_size(std::filesystem::path(out_dir) / names[0]), 1048576U);
}

// 次の 1 件を加えると 64 KiB を超える時点で 1 回の書き込みにまとめ、1 件で 64 KiB を超える記録を単独で書くことを確認する。
// potr-req: id=POTR-TRACE-FUNC-070; uuid=a73ee268-26f2-4ceb-99fb-7ad283bd5ed4
TEST_F(TraceRecorderTest, WriteBatch_SixtyFourKibBoundary)
{
    // Arrange
    write_config(out_dir); // [状態] - 記録を有効にし、詳細度を全文とする専用ファイルを作成する。

    // [状態] - recorder を作成する。
    // [状態確認] - potr_internal_trace_recorder_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, create());
    close_gate();   // [状態] - パケットの記録の書き込みを止める。
    record(1U, 4U); // [状態] - 通番 1 の記録 (148 バイト) を渡し、その書き込みが止まるまで待つ。

    // [状態確認] - 通番 1 の記録の書き込みが止まること。
    ASSERT_TRUE(wait_until([this] { return blocked_writes.load() == 1; }));

    // Pre-Assert

    // Act
    record(2U, 32624U); // [手順] - 1 件 32768 バイトの記録を 2 件渡す (合計 65536 バイト。64 KiB と一致)。
    record(3U, 32624U);
    record(4U, 32624U); // [手順] - 32768 バイトと 32772 バイトの記録を渡す (合計 65540 バイト。64 KiB の直後)。
    record(5U, 32628U);
    record(6U, 65535U); // [手順] - 1 件で 65680 バイト (64 KiB を超える) の記録を渡す。
    record(7U, 32624U); // [手順] - 32768 バイトと 32764 バイトの記録を渡す (合計 65532 バイト。64 KiB の直前)。
    record(8U, 32620U);
    open_gate(); // [手順] - 書き込みを再開させる。
    close();

    // Assert
    // [確認_正常系] - パケットの記録の書き込みが、148、65536 (2 件)、32768、32772、65680 (単独)、65532 (2 件) の順であること。
    EXPECT_EQ((std::vector<size_t>{148U, 65536U, 32768U, 32772U, 65680U, 65532U}), write_lengths());
    std::vector<entry> entries = read_only_file(out_dir);

    // [確認_正常系] - 記録ファイルに、通番 1 から 8 が順に並んでいること。
    EXPECT_EQ((std::vector<uint32_t>{1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U}), packet_seqs(entries));
    ASSERT_GE(entries.size(), 6U);       // [確認_正常系] - 記録ファイルの記録が 6 件以上あること。
    EXPECT_EQ(65535U, entries[5].saved); // [確認_正常系] - 64 KiB を超える記録の本文を、65535 バイト保存していること。
}

// 未出力の記録の使用率が 80% に達すると抑制を始め、書き出しが進んで 50% 以下になると解除することを確認する。
// メモリの上限は、サービスを開く時点の値で固定し、実行中の変更を反映しないことも確認する。
// potr-req: id=POTR-TRACE-FUNC-038; uuid=3b7233b5-a8e3-473f-8ad4-b6612b9f6d85
// potr-req: id=POTR-TRACE-FUNC-039; uuid=f48c5688-db77-4528-8493-f82bdf623cb2
// potr-req: id=POTR-TRACE-FUNC-041; uuid=9df99205-34e5-4f19-8b83-76031973088b
TEST_F(TraceRecorderTest, Suppression_StartsAtEightyPercentOfLimitFixedAtOpen)
{
    // Arrange
    // [状態] - メモリの上限を 1 MiB (80% は 838861 バイト) とする専用ファイルを作成する。
    write_config(out_dir, R"("verbosity": "full", "buffer_limit": 1048576)");

    // [状態] - recorder を作成する。
    // [状態確認] - potr_internal_trace_recorder_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, create());

    // [状態] - メモリの上限を 8 MiB、詳細度を先頭 60000 バイトに書き換え、反映されるまで待つ。
    write_config(out_dir, R"("verbosity": "head_n", "head_bytes": 60000, "buffer_limit": 8388608)");
    advance(1000);

    // [状態確認] - 詳細度が、先頭だけを保存する指定 (HEAD_N) に切り替わること。
    ASSERT_TRUE(wait_until([this] { return capture().verbosity == POTR_TRACE_VERBOSITY_HEAD_N; }));
    close_gate();   // [状態] - パケットの記録の書き込みを止める。
    record(1U, 4U); // [状態] - 通番 1 の記録 (使用量 156) を渡し、その書き込みが止まるまで待つ。

    // [状態確認] - 通番 1 の記録の書き込みが止まること。
    ASSERT_TRUE(wait_until([this] { return blocked_writes.load() == 1; }));

    // Pre-Assert

    // Act
    for (uint32_t i = 2U; i <= 14U; i++)
    {
        record(i, 60000U); // [手順] - 本文 60000 バイト (使用量 60152) の記録を 13 件渡す (使用量 782132、74.6%)。
    }

    int suppressing_before = potr_internal_trace_recorder_is_suppressing(recorder);
    record(15U, 60000U); // [手順] - もう 1 件渡す (使用量 842284、80.3%)。
    int suppressing_at_threshold = potr_internal_trace_recorder_is_suppressing(recorder);
    open_gate(); // [手順] - 書き込みを再開させ、抑制が解除されるまで待つ。
    bool released = wait_until([this] { return potr_internal_trace_recorder_is_suppressing(recorder) == 0; });
    close();

    // Assert
    EXPECT_EQ(0, suppressing_before); // [確認_正常系] - 80% 未満では抑制していないこと。

    // [確認_正常系] - サービスを開く時点の上限 1 MiB の 80% で抑制を始めること (書き換えた 8 MiB を使っていない)。
    EXPECT_EQ(1, suppressing_at_threshold);
    EXPECT_TRUE(released); // [確認_正常系] - 書き出しが進んだ後に、抑制を解除すること。

    // [確認_正常系] - 抑制の間に受け付けた記録を含め、通番 1 から 15 をすべて書き出していること。
    EXPECT_EQ(15U, packet_seqs(read_only_file(out_dir)).size());
}

// RAW モードでは抑制を行わず、空きに収まらない記録を欠落として数え、欠落の集計を記録に残すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-043; uuid=6a3d145b-f8bf-4e86-b0d3-b06b66c1c54e
// potr-req: id=POTR-TRACE-FUNC-046; uuid=804a174b-eba7-4fcd-a2f1-4171e69208cc
TEST_F(TraceRecorderTest, RawMode_NoSuppressionAndDropsAreSummarized)
{
    // Arrange
    // [状態] - メモリの上限を 1 MiB とする専用ファイルを作成し、RAW モードの通信種別で recorder を作成する。
    write_config(out_dir, R"("verbosity": "full", "buffer_limit": 1048576)");

    // [状態確認] - potr_internal_trace_recorder_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, create(POTR_TYPE_UNICAST_RAW));
    close_gate();   // [状態] - パケットの記録の書き込みを止める。
    record(1U, 4U); // [状態] - 通番 1 の記録を渡し、その書き込みが止まるまで待つ。

    // [状態確認] - 通番 1 の記録の書き込みが止まること。
    ASSERT_TRUE(wait_until([this] { return blocked_writes.load() == 1; }));

    // Pre-Assert

    // Act
    for (uint32_t i = 2U; i <= 21U; i++)
    {
        // [手順] - 本文 60000 バイト (使用量 60152) の記録を 20 件渡す (17 件で 1022740 バイト。18 件目から空きに収まらない)。
        record(i, 60000U);
    }

    int suppressing = potr_internal_trace_recorder_is_suppressing(recorder);
    open_gate(); // [手順] - 書き込みを再開させる。
    close();

    // Assert
    EXPECT_EQ(0, suppressing); // [確認_正常系] - 使用率が 80% を超えても、抑制していないこと。
    std::vector<entry> entries = read_only_file(out_dir);

    // [確認_正常系] - 空きに収まった通番 1 から 18 の 18 件を書き出していること。
    EXPECT_EQ(18U, packet_seqs(entries).size());
    std::vector<entry> sums = summaries(entries);
    uint64_t dropped = 0U;

    for (const entry &e : sums)
    {
        dropped += e.dropped;
    }

    EXPECT_EQ(3U, dropped);     // [確認_正常系] - 集計に残した欠落の件数の合計が 3 であること。
    ASSERT_GE(sums.size(), 2U); // [確認_正常系] - 記録ファイルに、集計が 2 件以上あること。

    // [確認_正常系] - 欠落を、欠落の集計 (DROPPED) として記録に残していること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_DROPPED, sums.front().reason);
}

// サービスを閉じる操作の開始後は、抑制を解除し、あふれた記録を欠落として数えることを確認する。
// potr-req: id=POTR-TRACE-FUNC-045; uuid=9d32ec9a-3216-41c7-8bfb-367d12ccc9b2
TEST_F(TraceRecorderTest, BeginClose_ReleasesSuppression)
{
    // Arrange
    // [状態] - メモリの上限を 1 MiB とする専用ファイルを作成する。
    write_config(out_dir, R"("verbosity": "full", "buffer_limit": 1048576)");

    // [状態] - recorder を作成する。
    // [状態確認] - potr_internal_trace_recorder_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, create());
    close_gate();   // [状態] - パケットの記録の書き込みを止める。
    record(1U, 4U); // [状態] - 通番 1 の記録を渡し、その書き込みが止まるまで待つ。

    // [状態確認] - 通番 1 の記録の書き込みが止まること。
    ASSERT_TRUE(wait_until([this] { return blocked_writes.load() == 1; }));

    for (uint32_t i = 2U; i <= 15U; i++)
    {
        record(i, 60000U); // [状態] - 本文 60000 バイトの記録を 14 件渡す (使用率 80.3%。抑制が始まる)。
    }

    // Pre-Assert
    ASSERT_EQ(1, potr_internal_trace_recorder_is_suppressing(recorder)); // [Pre-Assert確認_正常系] - 抑制していること。

    // Act
    // [手順] - potr_internal_trace_recorder_begin_close() を呼び出す。
    potr_internal_trace_recorder_begin_close(recorder);
    int suppressing_after = potr_internal_trace_recorder_is_suppressing(recorder);

    for (uint32_t i = 16U; i <= 20U; i++)
    {
        record(i, 60000U); // [手順] - 本文 60000 バイトの記録を 5 件渡す (3 件で空きがなくなる)。
    }

    int suppressing_full = potr_internal_trace_recorder_is_suppressing(recorder);
    advance(3000);                               // [手順] - 単調時計を 3 秒進める。
    potr_internal_trace_recorder_poll(recorder); // [手順] - potr_internal_trace_recorder_poll() を呼び出す。
    bool recording_after_poll = recording();
    open_gate(); // [手順] - 書き込みを再開させる。
    close();

    // Assert
    EXPECT_EQ(0, suppressing_after);   // [確認_正常系] - 閉じる操作の開始で、抑制を解除すること。
    EXPECT_EQ(0, suppressing_full);    // [確認_正常系] - 空きがなくなっても、抑制を始めないこと。
    EXPECT_TRUE(recording_after_poll); // [確認_正常系] - 停滞として受付を止めていないこと。
    std::vector<entry> entries = read_only_file(out_dir);
    EXPECT_EQ(18U, packet_seqs(entries).size()); // [確認_正常系] - 空きに収まった 18 件を書き出していること。
    uint64_t dropped = 0U;

    for (const entry &e : summaries(entries))
    {
        dropped += e.dropped;
    }

    EXPECT_EQ(2U, dropped); // [確認_正常系] - あふれた 2 件を、欠落として集計に残していること。
}

// 抑制中に 1 秒間出力が進まない場合に、通信スレッドの側で停滞を検出して受付を止め、抑制を解除し、
// 書き込みが戻った後に受付済みの記録を最後まで書き出し、集計を残してファイルを閉じることを確認する。
// potr-req: id=POTR-TRACE-FUNC-047; uuid=13933dcc-f7a1-467e-a5c5-5873e02ad5d9
// potr-req: id=POTR-TRACE-FUNC-049; uuid=97ae34f1-9f00-4095-8750-8443185e589b
// potr-req: id=POTR-TRACE-QUAL-002; uuid=2dcaf726-de2b-4d39-b02d-60269cd4d98c
TEST_F(TraceRecorderTest, Stall_HaltsAcceptanceThenFlushesAfterWriteReturns)
{
    // Arrange
    frozen_ns.store(500 * kNanosecondsPerSecond); // [状態] - 単調時計を 500 秒で止める。
    frozen.store(1);

    // [状態] - メモリの上限を 1 MiB とする専用ファイルを作成する。
    write_config(out_dir, R"("verbosity": "full", "buffer_limit": 1048576)");

    // [状態] - recorder を作成する。
    // [状態確認] - potr_internal_trace_recorder_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, create());
    close_gate();   // [状態] - パケットの記録の書き込みを止める。
    record(1U, 4U); // [状態] - 通番 1 の記録を渡し、その書き込みが止まるまで待つ。

    // [状態確認] - 通番 1 の記録の書き込みが止まること。
    ASSERT_TRUE(wait_until([this] { return blocked_writes.load() == 1; }));

    for (uint32_t i = 2U; i <= 15U; i++)
    {
        record(i, 60000U); // [状態] - 本文 60000 バイトの記録を 14 件渡す (使用率 80.3%。抑制が始まる)。
    }

    // Pre-Assert
    ASSERT_EQ(1, potr_internal_trace_recorder_is_suppressing(recorder)); // [Pre-Assert確認_正常系] - 抑制していること。

    // Act
    frozen_ns.fetch_add(999 * kNanosecondsPerMillisecond); // [手順] - 単調時計を 999 [ms] 進める。
    potr_internal_trace_recorder_poll(recorder);           // [手順] - potr_internal_trace_recorder_poll() を呼び出す。
    int suppressing_at_999 = potr_internal_trace_recorder_is_suppressing(recorder);
    int accepting_at_999 = potr_internal_trace_recorder_is_recording(recorder);
    int warnings_at_999 = count_logs(CPLAT_TRACE_LEVEL_WARNING, "no progress");
    frozen_ns.fetch_add(1 * kNanosecondsPerMillisecond); // [手順] - 単調時計をさらに 1 [ms] 進める。
    potr_internal_trace_recorder_poll(recorder);         // [手順] - potr_internal_trace_recorder_poll() を呼び出す。
    int suppressing_at_1000 = potr_internal_trace_recorder_is_suppressing(recorder);
    int accepting_at_1000 = potr_internal_trace_recorder_is_recording(recorder);
    int warnings_at_1000 = count_logs(CPLAT_TRACE_LEVEL_WARNING, "no progress");
    record(16U, 10U); // [手順] - 受付を止めた後に、記録を 2 件渡す。
    record(17U, 10U);
    frozen.store(0); // [手順] - 単調時計を動かし、書き込みを再開させる。
    open_gate();

    // [手順] - 受付済みの記録を書き終えてファイルを閉じたことが、診断出力に残るまで待つ。
    bool flushed = wait_until([this] { return count_logs(CPLAT_TRACE_LEVEL_WARNING, "written after the stall") == 1; });
    bool recording_after_flush = recording();
    std::vector<entry> entries = read_only_file(out_dir);
    close();

    // Assert
    EXPECT_EQ(1, suppressing_at_999);    // [確認_正常系] - 999 [ms] では、抑制を続けていること。
    EXPECT_EQ(1, accepting_at_999);      // [確認_正常系] - 999 [ms] では、記録を受け付けていること。
    EXPECT_EQ(0, accepting_at_1000);     // [確認_正常系] - 1000 [ms] で、記録の受付が止まること。
    EXPECT_EQ(0, warnings_at_999);       // [確認_正常系] - 999 [ms] では、停滞を診断出力に残していないこと。
    EXPECT_EQ(0, suppressing_at_1000);   // [確認_正常系] - 1000 [ms] で、抑制を解除すること (書き込みは止まったまま)。
    EXPECT_EQ(1, warnings_at_1000);      // [確認_正常系] - 1000 [ms] で、停滞を WARNING で診断出力に残すこと。
    EXPECT_TRUE(flushed);                // [確認_正常系] - 書き込みが戻った後に、書き終えたことを診断出力に残すこと。
    EXPECT_FALSE(recording_after_flush); // [確認_正常系] - ファイルを閉じた後は、記録を受け付けていないこと。
    std::vector<uint32_t> seqs = packet_seqs(entries);

    // [確認_正常系] - 書き出した記録が 15 件であること。(受付済みの通番 1 から 15 をすべて書き出したことの確認)
    ASSERT_EQ(15U, seqs.size());
    EXPECT_EQ(15U, seqs.back()); // [確認_正常系] - 最後に書き出した通番が 15 であること。
    std::vector<entry> sums = summaries(entries);
    ASSERT_FALSE(sums.empty()); // [確認_正常系] - 記録ファイルに集計があること。
    uint64_t dropped = 0U;

    for (const entry &e : sums)
    {
        dropped += e.dropped;
    }

    EXPECT_EQ(2U, dropped); // [確認_正常系] - 受付を止めた後の 2 件を、欠落として集計に残していること。

    // [確認_正常系] - 末尾の集計の理由が、停滞による停止 (STALLED) であること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_STALLED, sums.back().reason);

    // [確認_正常系] - close() の後も、記録ファイルが 1 個のままであること。
    EXPECT_EQ(1U, files_in(out_dir).size());
}

// 停滞で受付を止めた後、残りを書き終える前に閉じた場合も、残りを書き終え、集計の理由が停滞のままであることを確認する。
// 閉じる操作が受付を終えるまで書き込みを止め、トレースのスレッドが停滞に気付く前に閉じる順序に固定する。
// potr-req: id=POTR-TRACE-FUNC-049; uuid=97ae34f1-9f00-4095-8750-8443185e589b
TEST_F(TraceRecorderTest, Stall_CloseBeforeRestIsWritten_KeepsStalledReason)
{
    // Arrange
    prepare_stall();  // [サブ手順参照 名前=TraceRecorderTest.PrepareStall]
    record(16U, 10U); // [状態] - 受付を止めた後に、記録を 1 件渡す (欠落になる)。
    const int64_t reads_before_close = now_calls.load();

    // [状態] - 閉じる操作が受付を終えた後に、書き込みを再開させるスレッドを用意する。
    bool closing = false;
    std::thread helper(
        [&]
        {
            closing = wait_until([&] { return now_calls.load() > reads_before_close; });
            open_gate();
        });

    // Pre-Assert

    // Act
    close(); // [手順] - 書き込みを止めたまま potr_internal_trace_recorder_close() を呼び出す。
    helper.join();

    // Assert
    EXPECT_TRUE(closing); // [確認_正常系] - 閉じる操作が受付を終えた後に、書き込みを再開させていること。
    std::vector<entry> entries = read_only_file(out_dir);
    std::vector<uint32_t> seqs = packet_seqs(entries);
    std::vector<entry> sums = summaries(entries);
    ASSERT_EQ(15U, seqs.size()); // [確認_正常系] - 受付済みの 15 件を、最後まで書き出していること。
    EXPECT_EQ(15U, seqs.back()); // [確認_正常系] - 最後の記録が通番 15 であること。
    ASSERT_FALSE(sums.empty());  // [確認_正常系] - 集計があること。

    // [確認_正常系] - 末尾の集計の理由が、停滞による停止 (STALLED) であること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_STALLED, sums.back().reason);
    uint64_t dropped = 0U;
    uint64_t discarded = 0U;

    for (const entry &e : sums)
    {
        dropped += e.dropped;
        discarded += e.discarded;

        // [確認_正常系] - サービスを閉じたこと (CLOSED) を理由とする集計がないこと。
        EXPECT_NE(POTR_TRACE_SUMMARY_REASON_CLOSED, e.reason);
    }

    EXPECT_EQ(1U, dropped);   // [確認_正常系] - 受付を止めた後の 1 件を、欠落として残していること。
    EXPECT_EQ(0U, discarded); // [確認_正常系] - 捨てた件数が 0 であること。
}

// 停滞で受付を止めた後、閉じる操作の期限で残りを捨てた場合も、集計の理由が停滞のままで、捨てた件数を残すことを確認する。
// トレースのスレッドが停滞に気付く前に閉じる場合と、気付いた後に閉じる場合の順序を固定する。
// potr-req: id=POTR-TRACE-FUNC-049; uuid=97ae34f1-9f00-4095-8750-8443185e589b
// potr-req: id=POTR-TRACE-FUNC-072; uuid=fd0704c9-01ff-4d4e-96f4-cb5ec85457e0
TEST_F(TraceRecorderTest, Stall_CloseDeadline_KeepsStalledReasonAndDiscardedCount)
{
    for (const int noticed : {0, 1})
    {
        SCOPED_TRACE(noticed);

        // Arrange
        now_calls.store(0);
        blocked_writes.store(0);

        {
            std::lock_guard<std::mutex> guard{state_mutex};
            logs.clear();
        }

        prepare_stall(); // [サブ手順参照 名前=TraceRecorderTest.PrepareStall 回数=2]

        if (noticed != 0)
        {
            // [状態] - 1 回だけ書き込みを進め、次の書き込みが止まるまで待つ。スレッドは、その前に停滞に気付く。
            pass_one_write();

            // [状態確認] - 次の書き込みが止まること。(確認 1 回)
            ASSERT_TRUE(wait_until([this] { return blocked_writes.load() == 2; }));
        }

        const int64_t reads_before_close = now_calls.load();

        // [状態] - 閉じる操作の間に、単調時計を 1 秒進め、終了が指示された後に書き込みを再開させるスレッドを用意する。
        bool aborted = false;
        std::thread helper(
            [&]
            {
                if (wait_until([&] { return now_calls.load() > reads_before_close; }))
                {
                    frozen_ns.fetch_add(1000 * kNanosecondsPerMillisecond);
                    aborted = wait_clock_reads(3);
                }
                open_gate();
            });

        // Pre-Assert

        // Act
        close(); // [手順] - 書き込みを止めたまま potr_internal_trace_recorder_close() を呼び出す。
        helper.join();

        // Assert
        // [確認_異常系] - 終了が指示された後に、書き込みを再開させていること。(確認 2 回)
        EXPECT_TRUE(aborted);
        std::vector<entry> entries = read_only_file(out_dir);
        std::vector<entry> sums = summaries(entries);
        const uint64_t written = static_cast<uint64_t>(noticed) + 1U;

        // [確認_異常系] - 途中だった書き込みまでの記録が残っていること。(確認 2 回)
        EXPECT_EQ(written, packet_seqs(entries).size());
        ASSERT_EQ(1U, sums.size()); // [確認_異常系] - 集計が 1 件であること。(確認 2 回)

        // [確認_異常系] - 集計の理由が、停滞による停止 (STALLED) であること。(確認 2 回)
        EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_STALLED, sums[0].reason);

        // [確認_異常系] - 残りの記録の件数を、捨てた件数として残していること。(確認 2 回)
        EXPECT_EQ(15U - written, sums[0].discarded);

        // [確認_異常系] - 記録の終了の失敗と捨てた件数を、ERROR で診断出力に残していること。(確認 2 回)
        EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_ERROR, "records were not written within"));

        // Cleanup
        std::filesystem::remove_all(out_dir);
        std::filesystem::create_directories(out_dir);
    }
}

// 出力障害が発生した場合に、記録だけを止め、理由と件数を診断出力に残し、出力できる場合は記録にも集計を残すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-069; uuid=12a3a9f0-fac1-4d62-9e64-45f6ac4b23b3
// potr-req: id=POTR-TRACE-QUAL-006; uuid=b9a5dcfe-4ea3-4cc2-9ed9-9e316a8b5cc7
TEST_F(TraceRecorderTest, OutputFailure_StopsRecordingAndLeavesSummary)
{
    // Arrange
    write_config(out_dir); // [状態] - 記録を有効にする専用ファイルを作成する。

    // [状態] - recorder を作成する。
    // [状態確認] - potr_internal_trace_recorder_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, create());
    close_gate();    // [状態] - パケットの記録の書き込みを止める。
    record(1U, 10U); // [状態] - 通番 1 の記録を渡し、その書き込みが止まるまで待つ。

    // [状態確認] - 通番 1 の記録の書き込みが止まること。
    ASSERT_TRUE(wait_until([this] { return blocked_writes.load() == 1; }));
    record(2U, 10U); // [状態] - 通番 2、3 の記録を渡す (未出力のまま保持される)。
    record(3U, 10U);

    // [状態] - 次のパケットの記録の書き込みが、1 回だけ CPLAT_ERR_UNKNOWN を返すようにする。
    fail_packet_writes.store(1);

    // Pre-Assert

    // Act
    open_gate(); // [手順] - 書き込みを再開させる (通番 1 は書けて、通番 2、3 の書き込みが失敗する)。
    bool stopped = wait_until([this] { return !recording(); });
    bool logged_failure =
        wait_until([this] { return count_logs(CPLAT_TRACE_LEVEL_ERROR, "recording is stopped; failed to") == 1; });
    record(4U, 10U); // [手順] - 記録が止まった後に、記録を 1 件渡す。
    close();

    // Assert
    EXPECT_TRUE(stopped);        // [確認_異常系] - 記録を受け付けなくなること。
    EXPECT_TRUE(logged_failure); // [確認_異常系] - 停止の理由と件数を ERROR で診断出力に残すこと。
    std::vector<entry> entries = read_only_file(out_dir);
    ASSERT_EQ(2U, entries.size());     // [確認_異常系] - 記録ファイルに、パケットの記録 1 件と集計 1 件があること。
    EXPECT_EQ(1U, entries[0].seq_num); // [確認_異常系] - 障害の前に書けた通番 1 が残っていること。

    // [確認_異常系] - 集計の理由が、出力障害 (OUTPUT_FAILURE) であること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_OUTPUT_FAILURE, entries[1].reason);
    EXPECT_EQ(2U, entries[1].discarded); // [確認_異常系] - 書けなかった 2 件を、捨てた件数として集計に残していること。
}

// 専用ファイルが消えたまま 5 秒たつと記録を止めてファイルを閉じ、作成し直すと記録を再開して、復旧と再開を診断出力に残すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-011; uuid=b00cb8c8-75b8-4a8d-8ee8-50e09c5fb04c
// potr-req: id=POTR-TRACE-FUNC-012; uuid=29d220f9-415a-4638-a9d5-518f00f90a30
// potr-req: id=POTR-TRACE-FUNC-014; uuid=df167b98-56d9-453b-83b6-1769551f0ebc
// potr-req: id=POTR-TRACE-QUAL-006; uuid=b9a5dcfe-4ea3-4cc2-9ed9-9e316a8b5cc7
TEST_F(TraceRecorderTest, ConfigDisappears_StopsAfterGraceAndResumes)
{
    // Arrange
    write_config(out_dir); // [状態] - 記録を有効にする専用ファイルを作成する。

    // [状態] - recorder を作成する。
    // [状態確認] - potr_internal_trace_recorder_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, create());
    record(1U, 10U); // [状態] - 通番 1 の記録を渡す。

    // Pre-Assert

    // Act
    std::filesystem::remove(trace_path); // [手順] - 専用ファイルを削除し、単調時計を 1 秒進める (最初の失敗の検出)。
    advance(1000);
    bool warned = wait_until([this] { return count_logs(CPLAT_TRACE_LEVEL_WARNING) == 1; });
    bool recording_in_grace = recording();
    record(2U, 10U); // [手順] - 猶予の間に、通番 2 の記録を渡す。
    advance(5000);   // [手順] - 単調時計を 5 秒進める。
    bool stopped = wait_until([this] { return !recording(); });
    bool closed = wait_until([this] { return count_logs(CPLAT_TRACE_LEVEL_INFO, "recording stopped") == 1; });
    int errors_after_stop = count_logs(CPLAT_TRACE_LEVEL_ERROR);
    record(3U, 10U);       // [手順] - 記録が止まった後に、通番 3 の記録を渡す。
    write_config(out_dir); // [手順] - 専用ファイルを作成し直し、単調時計を 1 秒進める。
    advance(1000);
    bool resumed = wait_until([this] { return recording(); });
    record(4U, 10U); // [手順] - 通番 4 の記録を渡す。
    close();

    // Assert
    EXPECT_TRUE(warned);             // [確認_異常系] - 最初の失敗を WARNING で診断出力に残すこと。
    EXPECT_TRUE(recording_in_grace); // [確認_異常系] - 猶予の間は、記録を続けていること。
    EXPECT_TRUE(stopped);            // [確認_異常系] - 5 秒たつと、記録を受け付けなくなること。
    EXPECT_TRUE(closed);             // [確認_異常系] - 受付済みの記録を書いてファイルを閉じること。
    EXPECT_EQ(1, errors_after_stop); // [確認_異常系] - 停止の理由を ERROR で診断出力に 1 件残すこと。
    EXPECT_TRUE(resumed);            // [確認_正常系] - 専用ファイルを作成し直すと、記録を再開すること。

    // [確認_正常系] - 記録の再開を INFO で診断出力に残すこと。
    EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_INFO, "recording resumed"));
    std::vector<std::string> names = files_in(out_dir);
    ASSERT_EQ(2U, names.size()); // [確認_正常系] - 記録ファイルが 2 個 (停止の前と再開の後) であること。

    // [確認_正常系] - 停止の前のファイルに、通番 1、2 があること。
    EXPECT_EQ((std::vector<uint32_t>{1U, 2U}), packet_seqs(read_file(out_dir, names[0])));

    // [確認_正常系] - 再開の後のファイルに、通番 4 だけがあること (止まっている間の通番 3 はない)。
    EXPECT_EQ((std::vector<uint32_t>{4U}), packet_seqs(read_file(out_dir, names[1])));
}

// 専用ファイルの読み込みが権限の拒否などで失敗した場合に、猶予を設けずに記録を止めることを確認する。
// potr-req: id=POTR-TRACE-FUNC-013; uuid=8e4932f0-e718-481d-810f-851cfafa074c
TEST_F(TraceRecorderTest, ConfigReadFailure_StopsImmediately)
{
    // Arrange
    write_config(out_dir); // [状態] - 記録を有効にする専用ファイルを作成する。

    // [状態] - recorder を作成する。
    // [状態確認] - potr_internal_trace_recorder_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, create());
    record(1U, 10U); // [状態] - 通番 1 の記録を渡す。

    // Pre-Assert

    // Act
    // [手順] - 専用ファイルを開く cplat_file_open() が CPLAT_ERR_UNKNOWN を返すようにし、単調時計を 1 秒進める。
    fail_config_open.store(1);
    advance(1000);
    bool stopped = wait_until([this] { return !recording(); });
    bool closed = wait_until([this] { return count_logs(CPLAT_TRACE_LEVEL_INFO, "recording stopped") == 1; });
    int errors = count_logs(CPLAT_TRACE_LEVEL_ERROR);
    close();

    // Assert
    EXPECT_TRUE(stopped); // [確認_異常系] - 1 回の確認で、記録を受け付けなくなること。
    EXPECT_TRUE(closed);  // [確認_異常系] - 受付済みの記録を書いてファイルを閉じること。
    EXPECT_EQ(1, errors); // [確認_異常系] - 理由を ERROR で診断出力に 1 件残すこと。

    // [確認_異常系] - 記録ファイルに、通番 1 が残っていること。
    EXPECT_EQ((std::vector<uint32_t>{1U}), packet_seqs(read_only_file(out_dir)));
}

// 記録を始めるときに空き容量が下限を下回る場合、ファイルを作らずに待ち、理由を 1 回だけ診断出力に残すことを確認する。
// 下限の 2 倍に戻ると、新しいファイルで記録を始めることも確認する。
// potr-req: id=POTR-TRACE-FUNC-085; uuid=70b111ad-4a62-494d-b5aa-34afd7ab1e64
// potr-req: id=POTR-TRACE-FUNC-086; uuid=4c1a83e2-b093-465b-ba60-0f47f8aa6e05
TEST_F(TraceRecorderTest, LowSpace_AtOpenWaitsWithoutCreatingFile)
{
    // Arrange
    resource_ops = &kFakeResourceOps; // [状態] - 相手への要求に使う資源の確保と解放を数える処理を指定する。
    available_space.store(999U);      // [状態] - 使える空き容量を 999 バイトとする。
    write_config(out_dir, R"("verbosity": "full", "min_free_space": 1000)"); // [状態] - 下限を 1000 バイトとする。

    // Pre-Assert

    // Act
    int ret = create(); // [手順] - potr_internal_trace_recorder_create() を呼び出す。
    bool recording_at_open = recording();
    record(1U, 10U);                     // [手順] - 通番 1 の記録を渡す。
    bool checked = wait_space_checks(3); // [手順] - 空き容量の確認を 3 回待つ。
    size_t files_while_waiting = files_in(out_dir).size();
    int64_t resources_while_waiting = resource_created.load();
    int64_t creates_while_waiting = create_calls.load();
    available_space.store(2000U); // [手順] - 使える空き容量を 2000 バイトにして、記録の開始を待つ。
    advance(1000);
    bool resumed = wait_until([this] { return recording(); });
    record(2U, 10U); // [手順] - 通番 2 の記録を渡す。
    close();

    // Assert
    EXPECT_EQ(POTR_OK, ret);               // [確認_異常系] - サービスを開く処理の結果が成功であること。
    EXPECT_FALSE(recording_at_open);       // [確認_異常系] - 記録を受け付けていないこと。
    EXPECT_TRUE(checked);                  // [確認_異常系] - 止まっている間も、空き容量を調べていること。
    EXPECT_EQ(0U, files_while_waiting);    // [確認_異常系] - 止まっている間は、記録ファイルがないこと。
    EXPECT_EQ(0, creates_while_waiting);   // [確認_異常系] - 記録ファイルの作成を試みていないこと。
    EXPECT_EQ(0, resources_while_waiting); // [確認_異常系] - 相手への要求に使う資源を確保していないこと。

    // [確認_異常系] - 開始できない理由を、WARNING で 1 回だけ残していること。
    EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_WARNING,
                            "trace[service_id=1031]: recording is not started; free space in '" + out_dir +
                                "' is below min_free_space (available=999, min_free_space=1000, resumes at 2000)"));
    EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_WARNING)); // [確認_異常系] - ほかの WARNING がないこと。
    EXPECT_TRUE(resumed);                                // [確認_正常系] - 空き容量が戻ると、記録を受け付けること。

    // [確認_正常系] - 記録の再開を INFO で診断出力に残していること。
    EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_INFO,
                            "trace[service_id=1031]: recording resumed (output_dir=" + out_dir + ")"));

    // [確認_正常系] - 再開の後の通番 2 だけが、記録ファイルにあること。
    EXPECT_EQ((std::vector<uint32_t>{2U}), packet_seqs(read_only_file(out_dir)));
}

// 記録中に空き容量が下限を下回ると、受付を止めて受付済みの記録を書き終え、下限の 2 倍に戻ると再開することを確認する。
// 下限ちょうどでは止めず、2 倍の直前では再開しないことも確認する。
// potr-req: id=POTR-TRACE-FUNC-085; uuid=70b111ad-4a62-494d-b5aa-34afd7ab1e64
// potr-req: id=POTR-TRACE-FUNC-086; uuid=4c1a83e2-b093-465b-ba60-0f47f8aa6e05
TEST_F(TraceRecorderTest, LowSpace_StopsBelowLimitAndResumesAtTwice)
{
    // Arrange
    available_space.store(1000U); // [状態] - 使える空き容量を、下限ちょうどの 1000 バイトとする。

    // [状態] - 詳細度を先頭 5 バイト、下限を 1000 バイトとする専用ファイルを作成する。
    write_config(out_dir, R"("verbosity": "head_n", "head_bytes": 5, "min_free_space": 1000)");
    ASSERT_EQ(POTR_OK, create()); // [状態確認] - recorder を作成できること。

    // Pre-Assert

    // Act
    bool checked_at_limit = wait_space_checks(2); // [手順] - 下限ちょうどのまま、空き容量の確認を 2 回待つ。
    bool recording_at_limit = recording();
    close_gate();    // [手順] - パケットの記録の書き込みを止める。
    record(1U, 10U); // [手順] - 通番 1 の記録を渡し、その書き込みが止まるまで待つ。
    bool blocked = wait_until([this] { return blocked_writes.load() == 1; });
    ASSERT_TRUE(blocked); // [状態確認] - 書き込みが止まること。
    record(2U, 10U);      // [手順] - 通番 2、3 の記録を渡す (未出力のまま保持される)。
    record(3U, 10U);
    available_space.store(999U); // [手順] - 使える空き容量を 999 バイトにし、1 秒進めて、書き込みを再開させる。
    advance(1000);
    open_gate();
    bool stopped = wait_until([this] { return !recording(); });
    record(4U, 10U); // [手順] - 記録が止まった後に、通番 4 の記録を渡す。
    bool closed = wait_until([this] { return count_logs(CPLAT_TRACE_LEVEL_INFO, "recording stopped") == 1; });
    std::vector<entry> stopped_entries = read_only_file(out_dir);
    available_space.store(1999U); // [手順] - 使える空き容量を、2 倍の直前の 1999 バイトにし、確認を 3 回待つ。
    bool checked_before_twice = wait_space_checks(3);
    bool recording_before_twice = recording();
    available_space.store(2000U); // [手順] - 使える空き容量を、2 倍ちょうどの 2000 バイトにし、再開を待つ。
    advance(1000);
    bool resumed = wait_until([this] { return recording(); });
    record(5U, 10U); // [手順] - 通番 5 の記録を渡す。
    close();

    // Assert
    EXPECT_TRUE(checked_at_limit);         // [確認_正常系] - 記録中に、空き容量を調べていること。
    EXPECT_TRUE(recording_at_limit);       // [確認_正常系] - 下限ちょうどでは、記録を続けていること。
    EXPECT_TRUE(stopped);                  // [確認_異常系] - 下限を下回ると、記録を受け付けなくなること。
    EXPECT_TRUE(closed);                   // [確認_異常系] - 受付済みの記録を書いて、ファイルを閉じること。
    ASSERT_EQ(4U, stopped_entries.size()); // [確認_異常系] - パケットの記録 3 件と、集計 1 件があること。

    // [確認_異常系] - 受付済みの通番 1、2、3 を、書き終えていること。
    EXPECT_EQ((std::vector<uint32_t>{1U, 2U, 3U}), packet_seqs(stopped_entries));

    // [確認_異常系] - 集計の理由が、空き容量の不足 (LOW_DISK_SPACE) であること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_LOW_DISK_SPACE, stopped_entries[3].reason);
    EXPECT_EQ(0U, stopped_entries[3].discarded); // [確認_異常系] - 捨てた記録がないこと。

    // [確認_異常系] - 停止の理由を、WARNING で 1 回だけ残していること。
    EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_WARNING,
                            "trace[service_id=1031]: recording is stopped; free space in '" + out_dir +
                                "' is below min_free_space (available=999, min_free_space=1000, resumes at 2000)"));
    EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_WARNING)); // [確認_異常系] - ほかの WARNING がないこと。
    EXPECT_TRUE(checked_before_twice);                   // [確認_異常系] - 止まっている間も、空き容量を調べていること。
    EXPECT_FALSE(recording_before_twice);                // [確認_異常系] - 2 倍の直前では、再開しないこと。
    EXPECT_TRUE(resumed);                                // [確認_正常系] - 2 倍ちょうどで、再開すること。

    // [確認_正常系] - 記録の再開を INFO で診断出力に残していること。
    EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_INFO,
                            "trace[service_id=1031]: recording resumed (output_dir=" + out_dir + ")"));
    std::vector<std::string> names = files_in(out_dir);
    ASSERT_EQ(2U, names.size()); // [確認_正常系] - 前のファイルを残し、新しいファイルに記録していること。
    std::vector<entry> resumed_entries = read_file(out_dir, names[1]);

    // [確認_正常系] - 新しいファイルに、再開の後の通番 5 だけがあること。
    EXPECT_EQ((std::vector<uint32_t>{5U}), packet_seqs(resumed_entries));
    ASSERT_EQ(2U, resumed_entries.size());   // [確認_正常系] - 新しいファイルに、記録と集計が 1 件ずつあること。
    EXPECT_EQ(5U, resumed_entries[0].saved); // [確認_正常系] - 停止の前の詳細度 (先頭 5 バイト) を使っていること。

    // [確認_正常系] - 再開の後の集計の理由が、サービスを閉じたこと (CLOSED) であること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_CLOSED, resumed_entries[1].reason);
}

// ファイルを切り替えるときに空き容量が下限を下回っていれば、受付を止め、受付済みの記録を次のファイルに書き終えることを確認する。
// 1 秒ごとの確認が働かないよう、単調時計を止めて確認する。
// potr-req: id=POTR-TRACE-FUNC-085; uuid=70b111ad-4a62-494d-b5aa-34afd7ab1e64
TEST_F(TraceRecorderTest, LowSpace_AtRotationWritesRestToNextFile)
{
    // Arrange
    frozen_ns.store(500 * kNanosecondsPerSecond); // [状態] - 単調時計を 500 秒で止める。
    frozen.store(1);
    available_space.store(1000U); // [状態] - 使える空き容量を 1000 バイトとする。

    // [状態] - ファイル 1 個の容量を 1 MiB、下限を 1000 バイトとする専用ファイルを作成する。
    write_config(out_dir, R"("verbosity": "full", "file_size_limit": 1048576, "min_free_space": 1000)");
    ASSERT_EQ(POTR_OK, create()); // [状態確認] - recorder を作成できること。
    close_gate();                 // [状態] - パケットの記録の書き込みを止める。

    for (uint32_t i = 1U; i <= 20U; i++)
    {
        record(i, 60000U); // [状態] - 本文 60000 バイトの記録を 20 件渡す (17 件で 1 MiB に近づく)。
    }

    ASSERT_TRUE(wait_until([this] { return blocked_writes.load() == 1; })); // [状態確認] - 書き込みが止まること。
    available_space.store(999U); // [状態] - 使える空き容量を 999 バイトにする。

    // Pre-Assert

    // Act
    open_gate(); // [手順] - 書き込みを再開させ、記録が止まってファイルが閉じるまで待つ。
    bool stopped = wait_until([this] { return !recording(); });
    bool closed = wait_until([this] { return count_logs(CPLAT_TRACE_LEVEL_INFO, "recording stopped") == 1; });
    int64_t calls = space_calls.load();
    frozen.store(0);
    close();

    // Assert
    EXPECT_TRUE(stopped); // [確認_異常系] - 記録を受け付けなくなること。
    EXPECT_TRUE(closed);  // [確認_異常系] - 受付済みの記録を書いて、ファイルを閉じること。
    EXPECT_EQ(2, calls);  // [確認_異常系] - 空き容量を、記録の開始と切り替えの 2 回だけ調べていること。

    // [確認_異常系] - 停止の理由を WARNING で診断出力に残していること。
    EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_WARNING, "recording is stopped; free space in"));
    std::vector<std::string> names = files_in(out_dir);
    ASSERT_EQ(2U, names.size()); // [確認_異常系] - 記録ファイルが 2 個であること。
    std::vector<entry> first = read_file(out_dir, names[0]);
    std::vector<entry> second = read_file(out_dir, names[1]);
    EXPECT_EQ(17U, packet_seqs(first).size()); // [確認_異常系] - 前のファイルに、17 件の記録があること。

    // [確認_異常系] - 次のファイルに、残りの通番 18、19、20 があること。
    EXPECT_EQ((std::vector<uint32_t>{18U, 19U, 20U}), packet_seqs(second));
    ASSERT_EQ(4U, second.size()); // [確認_異常系] - 次のファイルに、集計が 1 件あること。

    // [確認_異常系] - 集計の理由が、空き容量の不足 (LOW_DISK_SPACE) であること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_LOW_DISK_SPACE, second[3].reason);
}

// 停止中に専用ファイルが変わった場合に、2 倍ではなく新しい下限と比べて記録を始めることを確認する。
// potr-req: id=POTR-TRACE-FUNC-087; uuid=91cd4daa-5216-43cd-ac5f-25764970d1b6
TEST_F(TraceRecorderTest, LowSpace_ConfigChangeWhileWaitingUsesNewLimit)
{
    // Arrange
    available_space.store(999U); // [状態] - 使える空き容量を 999 バイト、下限を 1000 バイトとする。
    write_config(out_dir, R"("verbosity": "full", "min_free_space": 1000)");
    ASSERT_EQ(POTR_OK, create()); // [状態確認] - recorder を作成できること。
    available_space.store(1500U); // [状態] - 使える空き容量を、下限と 2 倍の間の 1500 バイトにする。

    // Pre-Assert

    // Act
    bool checked = wait_space_checks(2); // [手順] - 専用ファイルを変えずに、空き容量の確認を 2 回待つ。
    bool recording_unchanged = recording();

    // [手順] - 下限を 1501 バイト、保存先を out2 に書き換え、確認を 2 回待つ。
    write_config(out2_dir, R"("verbosity": "full", "min_free_space": 1501)");
    bool checked_above = wait_space_checks(2);
    bool recording_above = recording();
    std::string checked_dir = last_space_path();

    // [手順] - 下限を 1500 バイトに書き換え、記録の開始を待つ。
    write_config(out2_dir, R"("verbosity": "full", "min_free_space": 1500)");
    advance(1000);
    bool resumed = wait_until([this] { return recording(); });
    record(1U, 10U); // [手順] - 通番 1 の記録を渡す。
    close();

    // Assert
    EXPECT_TRUE(checked);              // [確認_異常系] - 止まっている間も、空き容量を調べていること。
    EXPECT_FALSE(recording_unchanged); // [確認_異常系] - 設定が変わらない間は、2 倍に戻るまで再開しないこと。
    EXPECT_TRUE(checked_above);        // [確認_異常系] - 設定の変更の後も、空き容量を調べていること。
    EXPECT_FALSE(recording_above);     // [確認_異常系] - 新しい下限も下回る場合は、停止を続けること。
    EXPECT_EQ(out2_dir, checked_dir);  // [確認_正常系] - 新しい保存先の空き容量を調べていること。
    EXPECT_TRUE(resumed);              // [確認_正常系] - 新しい下限ちょうどで、記録を始めること。

    // [確認_異常系] - 停止の状態が続く間は、理由を 1 回だけ残していること。
    EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_WARNING, "is below min_free_space"));
    EXPECT_EQ(0U, files_in(out_dir).size()); // [確認_正常系] - 前の保存先に、ファイルを作っていないこと。

    // [確認_正常系] - 新しい保存先に、通番 1 の記録があること。
    EXPECT_EQ((std::vector<uint32_t>{1U}), packet_seqs(read_only_file(out2_dir)));
}

// 停止中に下限を 0 に変えた場合に、空き容量を調べずに記録を始めることを確認する。
// potr-req: id=POTR-TRACE-FUNC-084; uuid=0825f7c2-62a2-4a09-b6ab-fc284c73d59f
// potr-req: id=POTR-TRACE-FUNC-087; uuid=91cd4daa-5216-43cd-ac5f-25764970d1b6
TEST_F(TraceRecorderTest, LowSpace_ZeroLimitWhileWaitingStartsWithoutCheck)
{
    // Arrange
    available_space.store(0U); // [状態] - 使える空き容量を 0 バイト、下限を 1000 バイトとする。
    write_config(out_dir, R"("verbosity": "full", "min_free_space": 1000)");
    ASSERT_EQ(POTR_OK, create()); // [状態確認] - recorder を作成できること。

    // Pre-Assert
    ASSERT_FALSE(recording()); // [Pre-Assert確認_異常系] - 記録を受け付けていないこと。

    // Act
    write_config(out_dir, R"("verbosity": "full", "min_free_space": 0)"); // [手順] - 下限を 0 に書き換え、1 秒進める。
    advance(1000);
    bool started = wait_until([this] { return recording(); });
    int64_t calls = space_calls.load();
    bool checked = wait_config_checks(3); // [手順] - 専用ファイルの確認を 3 回待つ。
    bool still_recording = recording();
    int64_t calls_later = space_calls.load();
    close();

    // Assert
    EXPECT_TRUE(started);          // [確認_正常系] - 記録を受け付けること。
    EXPECT_TRUE(checked);          // [確認_正常系] - 専用ファイルの確認が続いていること。
    EXPECT_TRUE(still_recording);  // [確認_正常系] - 空き容量が 0 でも、記録を続けていること。
    EXPECT_EQ(calls, calls_later); // [確認_正常系] - 記録中に、空き容量を調べていないこと。
}

// 下限が 0 の場合に、空き容量が 0 でも記録し、空き容量を一度も調べないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-084; uuid=0825f7c2-62a2-4a09-b6ab-fc284c73d59f
TEST_F(TraceRecorderTest, LowSpace_ZeroLimitDisablesMonitoring)
{
    // Arrange
    available_space.store(0U);                                            // [状態] - 使える空き容量を 0 バイトとする。
    write_config(out_dir, R"("verbosity": "full", "min_free_space": 0)"); // [状態] - 下限を 0 とする。

    // Pre-Assert

    // Act
    int ret = create();                   // [手順] - potr_internal_trace_recorder_create() を呼び出す。
    record(1U, 10U);                      // [手順] - 通番 1 の記録を渡す。
    bool checked = wait_config_checks(3); // [手順] - 専用ファイルの確認を 3 回待つ。
    bool still_recording = recording();
    close();

    // Assert
    EXPECT_EQ(POTR_OK, ret);          // [確認_正常系] - サービスを開く処理の結果が成功であること。
    EXPECT_TRUE(checked);             // [確認_正常系] - 専用ファイルの確認が続いていること。
    EXPECT_TRUE(still_recording);     // [確認_正常系] - 記録を続けていること。
    EXPECT_EQ(0, space_calls.load()); // [確認_正常系] - 空き容量を一度も調べていないこと。

    // [確認_正常系] - 通番 1 の記録があること。
    EXPECT_EQ((std::vector<uint32_t>{1U}), packet_seqs(read_only_file(out_dir)));
}

// 下限を省略した場合に 1 GiB を下限とし、2 GiB で再開することを確認する。
// potr-req: id=POTR-TRACE-FUNC-084; uuid=0825f7c2-62a2-4a09-b6ab-fc284c73d59f
TEST_F(TraceRecorderTest, LowSpace_DefaultLimitIsOneGibibyte)
{
    // Arrange
    available_space.store(1073741823U); // [状態] - 使える空き容量を、1 GiB より 1 バイト小さい値とする。
    write_config(out_dir);              // [状態] - 下限を省略した専用ファイルを作成する。

    // Pre-Assert

    // Act
    int ret = create(); // [手順] - potr_internal_trace_recorder_create() を呼び出す。
    bool recording_at_open = recording();
    available_space.store(2147483647U); // [手順] - 使える空き容量を、2 GiB より 1 バイト小さい値にし、確認を 2 回待つ。
    bool checked = wait_space_checks(2);
    bool recording_before_twice = recording();
    available_space.store(2147483648U); // [手順] - 使える空き容量を 2 GiB にし、記録の開始を待つ。
    advance(1000);
    bool resumed = wait_until([this] { return recording(); });
    available_space.store(1073741824U); // [手順] - 使える空き容量を 1 GiB にし、確認を 2 回待つ。
    bool checked_at_limit = wait_space_checks(2);
    bool recording_at_limit = recording();
    close();

    // Assert
    EXPECT_EQ(POTR_OK, ret);         // [確認_異常系] - サービスを開く処理の結果が成功であること。
    EXPECT_FALSE(recording_at_open); // [確認_異常系] - 1 GiB 未満では、記録を始めないこと。

    // [確認_異常系] - 下限が 1 GiB、再開する空き容量が 2 GiB であることを、診断出力に残していること。
    EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_WARNING,
                            "(available=1073741823, min_free_space=1073741824, resumes at 2147483648)"));
    EXPECT_TRUE(checked);                 // [確認_異常系] - 止まっている間も、空き容量を調べていること。
    EXPECT_FALSE(recording_before_twice); // [確認_異常系] - 2 GiB 未満では、再開しないこと。
    EXPECT_TRUE(resumed);                 // [確認_正常系] - 2 GiB で再開すること。
    EXPECT_TRUE(checked_at_limit);        // [確認_正常系] - 再開の後も、空き容量を調べていること。
    EXPECT_TRUE(recording_at_limit);      // [確認_正常系] - 1 GiB ちょうどでは、記録を続けていること。
}

// 下限の 2 倍が 64 ビットに収まらない場合に、再開する空き容量を UINT64_MAX とすることを、桁あふれの境界で確認する。
// potr-req: id=POTR-TRACE-FUNC-086; uuid=4c1a83e2-b093-465b-ba60-0f47f8aa6e05
TEST_F(TraceRecorderTest, LowSpace_ResumeThresholdSaturates)
{
    // Arrange
    available_space.store(9223372036854775806U); // [状態] - 使える空き容量を 2 の 63 乗 - 2 バイトとする。

    // [状態] - 下限を、2 倍が収まる最大の値 (2 の 63 乗 - 1) とする専用ファイルを作成する。
    write_config(out_dir, R"("verbosity": "full", "min_free_space": 9223372036854775807)");
    ASSERT_EQ(POTR_OK, create()); // [状態確認] - recorder を作成できること。

    // Pre-Assert

    // Act
    // [手順] - 記録を無効にし、確認を待つ (次の設定で、理由をもう一度残させるため)。
    write_config(out_dir, R"("verbosity": "full")", false);
    bool disabled = wait_config_checks(2);

    // [手順] - 下限を、2 倍が収まらない最小の値 (2 の 63 乗) に書き換え、確認を 2 回待つ。
    write_config(out_dir, R"("verbosity": "full", "min_free_space": 9223372036854775808)");
    bool checked_min = wait_space_checks(2);
    available_space.store(UINT64_MAX - 1U); // [手順] - 使える空き容量を UINT64_MAX - 1 にし、確認を 2 回待つ。
    bool checked_below = wait_space_checks(2);
    bool recording_below = recording();
    available_space.store(UINT64_MAX); // [手順] - 使える空き容量を UINT64_MAX にし、再開を待つ。
    advance(1000);
    bool resumed = wait_until([this] { return recording(); });
    close();

    // Assert
    EXPECT_TRUE(disabled);      // [確認_正常系] - 記録を無効にする設定を読んでいること。
    EXPECT_TRUE(checked_min);   // [確認_異常系] - 止まっている間も、空き容量を調べていること。
    EXPECT_TRUE(checked_below); // [確認_異常系] - 空き容量を変えた後も、調べていること。

    // [確認_異常系] - 2 の 63 乗 - 1 の 2 倍を、そのまま再開する空き容量としていること。
    EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_WARNING,
                            "min_free_space=9223372036854775807, resumes at 18446744073709551614)"));

    // [確認_異常系] - 2 の 63 乗の 2 倍を、UINT64_MAX としていること。
    EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_WARNING,
                            "min_free_space=9223372036854775808, resumes at 18446744073709551615)"));
    EXPECT_FALSE(recording_below); // [確認_異常系] - UINT64_MAX - 1 では、再開しないこと。
    EXPECT_TRUE(resumed);          // [確認_正常系] - UINT64_MAX で、再開すること。
}

// 記録中に下限を引き上げた場合に、その変更を反映して記録を止めることを確認する。
// potr-req: id=POTR-TRACE-FUNC-007; uuid=f9171533-9635-4bc8-866e-08c864c71356
// potr-req: id=POTR-TRACE-FUNC-085; uuid=70b111ad-4a62-494d-b5aa-34afd7ab1e64
TEST_F(TraceRecorderTest, LowSpace_LimitRaisedWhileRecordingStops)
{
    // Arrange
    available_space.store(1500U); // [状態] - 使える空き容量を 1500 バイト、下限を 1000 バイトとする。
    write_config(out_dir, R"("verbosity": "full", "min_free_space": 1000)");
    ASSERT_EQ(POTR_OK, create()); // [状態確認] - recorder を作成できること。
    record(1U, 10U);              // [状態] - 通番 1 の記録を渡す。

    // Pre-Assert
    ASSERT_TRUE(recording()); // [Pre-Assert確認_正常系] - 記録を受け付けていること。

    // Act
    write_config(out_dir,
                 R"("verbosity": "full", "min_free_space": 1501)"); // [手順] - 下限を 1501 バイトに書き換える。
    advance(1000);
    bool stopped = wait_until([this] { return !recording(); });
    bool closed = wait_until([this] { return count_logs(CPLAT_TRACE_LEVEL_INFO, "recording stopped") == 1; });
    close();

    // Assert
    EXPECT_TRUE(stopped); // [確認_異常系] - 新しい下限を下回るため、記録を受け付けなくなること。
    EXPECT_TRUE(closed);  // [確認_異常系] - 受付済みの記録を書いて、ファイルを閉じること。

    // [確認_異常系] - 新しい下限と、その 2 倍を診断出力に残していること。
    EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_WARNING, "(available=1500, min_free_space=1501, resumes at 3002)"));
    std::vector<entry> sums = summaries(read_only_file(out_dir));
    ASSERT_EQ(1U, sums.size()); // [確認_異常系] - 集計が 1 件であること。

    // [確認_異常系] - 集計の理由が、空き容量の不足 (LOW_DISK_SPACE) であること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_LOW_DISK_SPACE, sums[0].reason);
}

// 停止中に記録を無効にした場合に、空き容量が戻っても再開せず、空き容量も調べないことを確認する。
// 有効に戻したときも空き容量が足りなければ、開始できない理由をもう一度残すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-087; uuid=91cd4daa-5216-43cd-ac5f-25764970d1b6
TEST_F(TraceRecorderTest, LowSpace_DisableWhileWaitingPreventsResume)
{
    // Arrange
    available_space.store(999U); // [状態] - 使える空き容量を 999 バイト、下限を 1000 バイトとする。
    write_config(out_dir, R"("verbosity": "full", "min_free_space": 1000)");
    ASSERT_EQ(POTR_OK, create()); // [状態確認] - recorder を作成できること。

    // Pre-Assert

    // Act
    write_config(out_dir, R"("verbosity": "full", "min_free_space": 1000)", false); // [手順] - 記録を無効にする。
    bool disabled = wait_config_checks(2);
    int64_t calls = space_calls.load();
    available_space.store(5000U); // [手順] - 使える空き容量を 5000 バイトにし、専用ファイルの確認を 3 回待つ。
    bool checked = wait_config_checks(3);
    bool recording_disabled = recording();
    int64_t calls_disabled = space_calls.load();
    available_space.store(999U); // [手順] - 使える空き容量を 999 バイトに戻し、記録を有効にして、確認を 2 回待つ。
    write_config(out_dir, R"("verbosity": "full", "min_free_space": 1000)");
    bool checked_enabled = wait_space_checks(2);
    bool recording_enabled = recording();
    close();

    // Assert
    EXPECT_TRUE(disabled);            // [確認_正常系] - 記録を無効にする設定を読んでいること。
    EXPECT_TRUE(checked);             // [確認_正常系] - 専用ファイルの確認が続いていること。
    EXPECT_FALSE(recording_disabled); // [確認_正常系] - 空き容量が戻っても、再開しないこと。
    EXPECT_EQ(calls, calls_disabled); // [確認_正常系] - 無効にした後は、空き容量を調べていないこと。
    EXPECT_TRUE(checked_enabled);     // [確認_異常系] - 有効に戻した後は、空き容量を調べていること。
    EXPECT_FALSE(recording_enabled);  // [確認_異常系] - 空き容量が足りないため、記録を始めないこと。

    // [確認_異常系] - 開始できない理由を、状態が変わるたびに 1 回、合計 2 回残していること。
    EXPECT_EQ(2, count_logs(CPLAT_TRACE_LEVEL_WARNING, "recording is not started; free space in"));
    EXPECT_EQ(0U, files_in(out_dir).size()); // [確認_異常系] - 記録ファイルを作っていないこと。
}

// 停止中に専用ファイルが消えたまま 5 秒たった場合に、空き容量が戻っても再開しないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-087; uuid=91cd4daa-5216-43cd-ac5f-25764970d1b6
TEST_F(TraceRecorderTest, LowSpace_ConfigFailureWhileWaitingPreventsResume)
{
    // Arrange
    available_space.store(999U); // [状態] - 使える空き容量を 999 バイト、下限を 1000 バイトとする。
    write_config(out_dir, R"("verbosity": "full", "min_free_space": 1000)");
    ASSERT_EQ(POTR_OK, create()); // [状態確認] - recorder を作成できること。

    // Pre-Assert

    // Act
    std::filesystem::remove(trace_path); // [手順] - 専用ファイルを削除し、1 秒進める (最初の失敗の検出)。
    advance(1000);
    bool warned = wait_until([this] { return count_logs(CPLAT_TRACE_LEVEL_WARNING, "disappeared") == 1; });
    advance(5000); // [手順] - 5 秒進め、設定の失敗による停止を待つ。
    bool failed = wait_until([this] { return count_logs(CPLAT_TRACE_LEVEL_ERROR, "did not recover") == 1; });
    available_space.store(5000U); // [手順] - 使える空き容量を 5000 バイトにし、専用ファイルの確認を 3 回待つ。
    bool checked = wait_config_checks(3);
    bool recording_after = recording();
    close();

    // Assert
    EXPECT_TRUE(warned);           // [確認_異常系] - 専用ファイルが消えたことを、WARNING で残していること。
    EXPECT_TRUE(failed);           // [確認_異常系] - 設定の失敗による停止を、ERROR で残していること。
    EXPECT_TRUE(checked);          // [確認_異常系] - 専用ファイルの確認が続いていること。
    EXPECT_FALSE(recording_after); // [確認_異常系] - 空き容量が戻っても、再開しないこと。
}

// 記録中に空き容量を取得できない場合に、記録を続け、警告を 1 回だけ残すことを確認する。
// 取得できるようになった後にまた失敗した場合は、もう一度残すことも確認する。
// potr-req: id=POTR-TRACE-FUNC-088; uuid=a8f81757-a0e7-4ffc-8879-76b649b48e26
TEST_F(TraceRecorderTest, SpaceQueryFailure_ContinuesAndWarnsOncePerFailure)
{
    // Arrange
    fail_space.store(1);          // [状態] - cplat_path_get_disk_space() が、詳細を EIO として失敗するようにする。
    available_space.store(1000U); // [状態] - 取得できた場合の空き容量を 1000 バイト、下限を 1000 バイトとする。
    write_config(out_dir, R"("verbosity": "full", "min_free_space": 1000)");

    // [状態] - 警告の全文を、OS の説明を含めて用意する。
    cplat_error detail;
    char detail_text[160] = "";
    cplat_error_capture_errno(&detail, EIO);

    // [状態確認] - cplat_error_message() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_error_message(detail_text, sizeof(detail_text), &detail));
    const std::string warning = "trace[service_id=1031]: cannot get free space of '" + out_dir +
                                "'; recording continues without the check (" + detail_text + ")";

    // Pre-Assert

    // Act
    int ret = create(); // [手順] - potr_internal_trace_recorder_create() を呼び出す。
    bool recording_at_open = recording();
    int warnings_at_open = count_logs(CPLAT_TRACE_LEVEL_WARNING, warning);
    bool checked_failing = wait_space_checks(3); // [手順] - 失敗したまま、空き容量の確認を 3 回待つ。
    int warnings_failing = count_logs(CPLAT_TRACE_LEVEL_WARNING, warning);
    fail_space.store(0); // [手順] - 取得できるようにし、確認を 2 回待つ。
    bool checked_recovered = wait_space_checks(2);
    int warnings_recovered = count_logs(CPLAT_TRACE_LEVEL_WARNING, warning);
    fail_space.store(1); // [手順] - もう一度失敗するようにし、確認を 3 回待つ。
    bool checked_again = wait_space_checks(3);
    int warnings_again = count_logs(CPLAT_TRACE_LEVEL_WARNING, warning);
    bool still_recording = recording();
    record(1U, 10U); // [手順] - 通番 1 の記録を渡す。
    close();

    // Assert
    EXPECT_EQ(POTR_OK, ret);          // [確認_異常系] - サービスを開く処理の結果が成功であること。
    EXPECT_TRUE(recording_at_open);   // [確認_異常系] - 取得できなくても、記録を始めること。
    EXPECT_EQ(1, warnings_at_open);   // [確認_異常系] - 取得できない理由を、WARNING で残していること。
    EXPECT_TRUE(checked_failing);     // [確認_異常系] - 取得できない間も、調べ直していること。
    EXPECT_EQ(1, warnings_failing);   // [確認_異常系] - 失敗が続く間は、警告を増やさないこと。
    EXPECT_TRUE(checked_recovered);   // [確認_正常系] - 取得できるようになった後も、調べていること。
    EXPECT_EQ(1, warnings_recovered); // [確認_正常系] - 取得できた場合は、警告を増やさないこと。
    EXPECT_TRUE(checked_again);       // [確認_異常系] - もう一度失敗した後も、調べていること。
    EXPECT_EQ(2, warnings_again);     // [確認_異常系] - もう一度失敗した場合に、1 回だけ警告を増やすこと。
    EXPECT_TRUE(still_recording);     // [確認_異常系] - 記録を続けていること。

    // [確認_異常系] - 通番 1 の記録があること。
    EXPECT_EQ((std::vector<uint32_t>{1U}), packet_seqs(read_only_file(out_dir)));
}

// 停止中に空き容量を取得できない場合に、停止を続け、記録を続ける旨の警告を残さないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-088; uuid=a8f81757-a0e7-4ffc-8879-76b649b48e26
TEST_F(TraceRecorderTest, SpaceQueryFailure_WhileWaitingKeepsWaiting)
{
    // Arrange
    available_space.store(999U); // [状態] - 使える空き容量を 999 バイト、下限を 1000 バイトとする。
    write_config(out_dir, R"("verbosity": "full", "min_free_space": 1000)");
    ASSERT_EQ(POTR_OK, create()); // [状態確認] - recorder を作成できること。

    // Pre-Assert

    // Act
    fail_space.store(1); // [手順] - 空き容量を取得できないようにし、確認を 3 回待つ。
    bool checked = wait_space_checks(3);
    bool recording_failing = recording();
    int warnings_failing = count_logs(CPLAT_TRACE_LEVEL_WARNING, "cannot get free space");
    available_space.store(2000U); // [手順] - 2000 バイトを取得できるようにし、再開を待つ。
    fail_space.store(0);
    advance(1000);
    bool resumed = wait_until([this] { return recording(); });
    close();

    // Assert
    EXPECT_TRUE(checked);            // [確認_異常系] - 取得できない間も、調べ直していること。
    EXPECT_FALSE(recording_failing); // [確認_異常系] - 停止を続けていること。
    EXPECT_EQ(0, warnings_failing);  // [確認_異常系] - 記録を続ける旨の警告を残していないこと。
    EXPECT_TRUE(resumed);            // [確認_正常系] - 取得できるようになり、2 倍以上であれば再開すること。
}

// 空き容量の不足で受付を止めた後、受付済みの記録の書き込みに失敗した場合に、出力障害による停止として扱い、再開しないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-069; uuid=12a3a9f0-fac1-4d62-9e64-45f6ac4b23b3
TEST_F(TraceRecorderTest, LowSpace_WriteFailureWhileFlushingPreventsResume)
{
    // Arrange
    available_space.store(1000U); // [状態] - 使える空き容量を 1000 バイト、下限を 1000 バイトとする。
    write_config(out_dir, R"("verbosity": "full", "min_free_space": 1000)");
    ASSERT_EQ(POTR_OK, create()); // [状態確認] - recorder を作成できること。
    close_gate();                 // [状態] - パケットの記録の書き込みを止める。
    record(1U, 10U);              // [状態] - 通番 1 の記録を渡し、その書き込みが止まるまで待つ。
    ASSERT_TRUE(wait_until([this] { return blocked_writes.load() == 1; })); // [状態確認] - 書き込みが止まること。
    record(2U, 10U);             // [状態] - 通番 2 の記録を渡す (未出力のまま保持される)。
    fail_packet_writes.store(1); // [状態] - 次のパケットの記録の書き込みが、1 回だけ失敗するようにする。

    // Pre-Assert

    // Act
    available_space.store(999U); // [手順] - 使える空き容量を 999 バイトにし、1 秒進めて、書き込みを再開させる。
    advance(1000);
    open_gate();
    bool failed = wait_until([this] { return count_logs(CPLAT_TRACE_LEVEL_ERROR, "failed to write") == 1; });
    available_space.store(5000U); // [手順] - 使える空き容量を 5000 バイトにし、専用ファイルの確認を 3 回待つ。
    bool checked = wait_config_checks(3);
    bool recording_after = recording();
    close();

    // Assert
    // [確認_異常系] - 空き容量の不足による停止を、WARNING で残していること。
    EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_WARNING, "recording is stopped; free space in"));
    EXPECT_TRUE(failed);           // [確認_異常系] - 書き込みの失敗を、ERROR で残していること。
    EXPECT_TRUE(checked);          // [確認_異常系] - 専用ファイルの確認が続いていること。
    EXPECT_FALSE(recording_after); // [確認_異常系] - 空き容量が戻っても、再開しないこと。
    std::vector<entry> sums = summaries(read_only_file(out_dir));
    ASSERT_EQ(1U, sums.size()); // [確認_異常系] - 集計が 1 件であること。

    // [確認_異常系] - 集計の理由が、出力障害 (OUTPUT_FAILURE) であること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_OUTPUT_FAILURE, sums[0].reason);
}

// 書き出しの停滞で受付を止めた場合は、空き容量も下回っていても停滞による停止として扱い、空き容量が戻っても再開しないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-049; uuid=97ae34f1-9f00-4095-8750-8443185e589b
TEST_F(TraceRecorderTest, LowSpace_AfterStallKeepsStalledReasonAndDoesNotResume)
{
    // Arrange
    prepare_stall();           // [サブ手順参照 名前=TraceRecorderTest.PrepareStall]
    available_space.store(0U); // [状態] - 使える空き容量を 0 バイトにする。

    // Pre-Assert

    // Act
    open_gate(); // [手順] - 書き込みを再開させ、ファイルが閉じるまで待つ。
    bool closed = wait_until([this] { return count_logs(CPLAT_TRACE_LEVEL_WARNING, "written after the stall") == 1; });
    available_space.store(UINT64_MAX); // [手順] - 使える空き容量を戻し、専用ファイルの確認を 3 回待つ。
    frozen.store(0);
    bool checked = wait_config_checks(3);
    bool recording_after = recording();
    close();

    // Assert
    EXPECT_TRUE(closed);           // [確認_異常系] - 受付済みの記録を書いて、ファイルを閉じること。
    EXPECT_TRUE(checked);          // [確認_異常系] - 専用ファイルの確認が続いていること。
    EXPECT_FALSE(recording_after); // [確認_異常系] - 空き容量が戻っても、再開しないこと。

    // [確認_異常系] - 空き容量の不足による停止を、診断出力に残していないこと。
    EXPECT_EQ(0, count_logs(CPLAT_TRACE_LEVEL_WARNING, "is below min_free_space"));
    std::vector<entry> sums = summaries(read_only_file(out_dir));
    ASSERT_FALSE(sums.empty()); // [確認_異常系] - 集計があること。

    // [確認_異常系] - 末尾の集計の理由が、停滞による停止 (STALLED) であること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_STALLED, sums.back().reason);
}

// 空き容量の不足で受付を止めた後、残りを書き終える前に閉じる操作の期限が過ぎた場合も、
// 集計の理由が空き容量の不足のままで、捨てた件数を残すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-072; uuid=fd0704c9-01ff-4d4e-96f4-cb5ec85457e0
TEST_F(TraceRecorderTest, LowSpace_CloseDeadlineKeepsReasonAndDiscardedCount)
{
    // Arrange
    frozen_ns.store(500 * kNanosecondsPerSecond); // [状態] - 単調時計を 500 秒で止める。
    frozen.store(1);
    available_space.store(1000U); // [状態] - 使える空き容量を 1000 バイト、下限を 1000 バイトとする。
    write_config(out_dir, R"("verbosity": "full", "min_free_space": 1000)");
    ASSERT_EQ(POTR_OK, create()); // [状態確認] - recorder を作成できること。
    close_gate();                 // [状態] - パケットの記録の書き込みを止める。
    record(1U, 60000U);           // [状態] - 通番 1 の記録を渡し、その書き込みが止まるまで待つ。
    ASSERT_TRUE(wait_until([this] { return blocked_writes.load() == 1; })); // [状態確認] - 書き込みが止まること。
    record(2U, 60000U); // [状態] - 通番 2、3 の記録を渡す (1 件ずつ書き込まれる)。
    record(3U, 60000U);
    available_space.store(999U); // [状態] - 使える空き容量を 999 バイトにし、単調時計を 1 秒進める。
    frozen_ns.fetch_add(1000 * kNanosecondsPerMillisecond);
    pass_one_write(); // [状態] - 書き込みを 1 回だけ進め、受付を止めた後の、次の書き込みが止まるまで待つ。
    ASSERT_TRUE(wait_until([this] { return blocked_writes.load() == 2; })); // [状態確認] - 書き込みが止まること。
    ASSERT_FALSE(recording());                                              // [状態確認] - 記録を受け付けていないこと。
    const int64_t reads_before_close = now_calls.load();

    // [状態] - 閉じる操作の間に、単調時計を 1 秒進め、終了が指示された後に書き込みを再開させるスレッドを用意する。
    bool aborted = false;
    std::thread helper(
        [&]
        {
            if (wait_until([&] { return now_calls.load() > reads_before_close; }))
            {
                frozen_ns.fetch_add(1000 * kNanosecondsPerMillisecond);
                aborted = wait_clock_reads(3);
            }
            open_gate();
        });

    // Pre-Assert

    // Act
    close(); // [手順] - 書き込みを止めたまま potr_internal_trace_recorder_close() を呼び出す。
    helper.join();

    // Assert
    EXPECT_TRUE(aborted); // [確認_異常系] - 終了が指示された後に、書き込みを再開させていること。
    std::vector<entry> entries = read_only_file(out_dir);
    std::vector<entry> sums = summaries(entries);

    // [確認_異常系] - 途中だった書き込みまでの、通番 1、2 があること。
    EXPECT_EQ((std::vector<uint32_t>{1U, 2U}), packet_seqs(entries));
    ASSERT_EQ(1U, sums.size()); // [確認_異常系] - 集計が 1 件であること。

    // [確認_異常系] - 集計の理由が、空き容量の不足 (LOW_DISK_SPACE) であること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_LOW_DISK_SPACE, sums[0].reason);
    EXPECT_EQ(1U, sums[0].discarded); // [確認_異常系] - 捨てた件数が 1 であること。
}

// close の開始から 1 秒たっても書き終わらない場合に、終了の指示を受けたスレッドが、途中の書き込みを終えて残りを捨て、
// 打ち切りの集計を書いて閉じ、close がスレッドの終了を待って戻ることを確認する。
// potr-req: id=POTR-TRACE-FUNC-072; uuid=fd0704c9-01ff-4d4e-96f4-cb5ec85457e0
// potr-req: id=POTR-TRACE-FUNC-073; uuid=67009c76-628b-4f22-b5f3-28c24ec7851a
TEST_F(TraceRecorderTest, CloseDeadline_DiscardsRestAndWritesSummary)
{
    // Arrange
    write_config(out_dir);                        // [状態] - 記録を有効にする専用ファイルを作成する。
    frozen_ns.store(500 * kNanosecondsPerSecond); // [状態] - 単調時計を 500 秒で止める。
    frozen.store(1);

    // [状態] - recorder を作成する。
    // [状態確認] - potr_internal_trace_recorder_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, create());
    close_gate();    // [状態] - パケットの記録の書き込みを止める。
    record(1U, 10U); // [状態] - 通番 1 の記録を渡し、その書き込みが止まるまで待つ。

    // [状態確認] - 通番 1 の記録の書き込みが止まること。
    ASSERT_TRUE(wait_until([this] { return blocked_writes.load() == 1; }));
    record(2U, 10U); // [状態] - 通番 2、3 の記録を渡す (未出力のまま保持される)。
    record(3U, 10U);

    // [状態] - close() が書き出しの待機に入ってから単調時計を 1 秒進め、終了を指示した後の待機に入ってから書き込みを再開させるスレッドを用意する。
    const int64_t waits_before = condvar_waits.load();
    bool waited = false;
    std::thread helper(
        [&]
        {
            waited = pass_close_seconds(waits_before, 1, true);
            open_gate();
        });

    // Pre-Assert

    // Act
    close(); // [手順] - potr_internal_trace_recorder_close() を呼び出す。
    helper.join();

    // Assert
    EXPECT_TRUE(waited); // [確認_異常系] - close() が、書き出しの待機と、終了を指示した後の待機に入ったこと。
    std::vector<entry> entries = read_only_file(out_dir);
    ASSERT_EQ(2U, entries.size());     // [確認_異常系] - 記録ファイルに、パケットの記録 1 件と集計 1 件があること。
    EXPECT_EQ(1U, entries[0].seq_num); // [確認_異常系] - 途中だった通番 1 の書き込みを終えていること。

    // [確認_異常系] - 集計の理由が、close() の期限による打ち切り (CLOSE_DEADLINE) であること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_CLOSE_DEADLINE, entries[1].reason);
    EXPECT_EQ(2U, entries[1].discarded);  // [確認_異常系] - 捨てた件数が 2 であること。
    EXPECT_EQ(1, joins_done.load());      // [確認_異常系] - close() がスレッドの終了を待っていること。
    EXPECT_EQ(0, holding_creates.load()); // [確認_異常系] - スレッドを切り離していないこと。

    // [確認_異常系] - 記録の終了の失敗と捨てた件数を、ERROR で診断出力に残していること。
    EXPECT_EQ(1, count_logs(CPLAT_TRACE_LEVEL_ERROR, "records were not written within"));
}

// 終了を指示してから 1 秒たってもスレッドが終わらない場合に、close が未出力の状況を診断出力に残し、
// ライブラリへの参照を保持させたうえでスレッドを切り離して戻ること、切り離したスレッドが、書き込みが戻った後に
// 残りを捨てて集計を書き、資源を解放して終わり、診断出力へ出力しないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-074; uuid=6a23265e-07fe-47f2-98c3-8aeb786b4b06
// potr-req: id=POTR-TRACE-FUNC-075; uuid=0e3bd807-ccbf-4973-9a12-6b5c224fcec1
// potr-req: id=POTR-TRACE-QUAL-003; uuid=742d5578-b535-4885-8511-9839694fc29f
// potr-req: id=POTR-TRACE-QUAL-004; uuid=2f273f9f-6911-4eb2-9500-2ebeed44e0a1
// potr-req: id=POTR-TRACE-QUAL-005; uuid=47d13f0d-cbe8-4602-b124-951da72bcfa6
TEST_F(TraceRecorderTest, CloseDetach_ThreadDiscardsAndFreesAfterWriteReturns)
{
    // Arrange
    write_config(out_dir);                        // [状態] - 記録を有効にする専用ファイルを作成する。
    frozen_ns.store(500 * kNanosecondsPerSecond); // [状態] - 単調時計を 500 秒で止める。
    frozen.store(1);

    // [状態] - recorder を作成する。
    // [状態確認] - potr_internal_trace_recorder_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, create());
    close_gate();    // [状態] - パケットの記録の書き込みを止める。
    record(1U, 10U); // [状態] - 通番 1 の記録を渡し、その書き込みが止まるまで待つ。

    // [状態確認] - 通番 1 の記録の書き込みが止まること。
    ASSERT_TRUE(wait_until([this] { return blocked_writes.load() == 1; }));
    record(2U, 10U); // [状態] - 通番 2 の記録を渡す (未出力のまま保持される)。

    // [状態] - close() が書き出しの待機と終了の待機に入るたびに、単調時計を 1 秒進めるスレッドを用意する。
    const int64_t waits_before = condvar_waits.load();
    bool waited = false;
    std::thread helper([&] { waited = pass_close_seconds(waits_before, 2, false); });

    // Pre-Assert

    // Act
    close(); // [手順] - 書き込みを止めたまま potr_internal_trace_recorder_close() を呼び出す。
    helper.join();
    size_t logs_after_close = log_count();
    int detach_errors = count_logs(CPLAT_TRACE_LEVEL_ERROR, "detaching it with");
    int64_t holding_after_close = holding_creates.load();
    int64_t condvar_disposes_after_close = condvar_disposes.load();
    size_t entries_after_close = read_only_file(out_dir).size();
    open_gate(); // [手順] - 書き込みを再開させる。

    // [手順] - 見届け役のスレッドによる、トレースのスレッドの終了の待機 (cplat_thread_join()) が戻るまで待つ。
    bool thread_finished = wait_until([this] { return joins_done.load() == 1; });

    // Assert
    // [確認_異常系] - close() が、書き出しの待機 1 秒の後も終了を待ち、さらに 1 秒が過ぎると戻ること。(単調時計は 2 秒より進まない)
    EXPECT_TRUE(waited);
    EXPECT_EQ(1, detach_errors);       // [確認_異常系] - 切り離す前に、未出力の状況を ERROR で診断出力に残すこと。
    EXPECT_EQ(1, holding_after_close); // [確認_異常系] - ライブラリへの参照を保持するスレッドを 1 回作成していること。

    // [確認_異常系] - 見届け役のスレッドを切り離していること (cplat_thread_detach() が 1 回)。
    EXPECT_EQ(1, detaches.load());

    // [確認_異常系] - close() が戻った時点では、recorder の資源を解放していないこと。
    EXPECT_EQ(0, condvar_disposes_after_close);
    EXPECT_EQ(0U, entries_after_close); // [確認_異常系] - close() が戻った時点では、記録ファイルに記録がないこと。

    // [確認_異常系] - 書き込みが戻った後に、スレッドが終わり、ライブラリへの参照を手放せること。
    EXPECT_TRUE(thread_finished);
    std::vector<entry> entries = read_only_file(out_dir);

    // [確認_異常系] - 記録ファイルが最後まで読み出せ、パケットの記録 1 件と集計 1 件があること。
    ASSERT_EQ(2U, entries.size());
    EXPECT_EQ(1U, entries[0].seq_num); // [確認_異常系] - 途中だった通番 1 の書き込みを終えていること。

    // [確認_異常系] - 集計の理由が、close() の期限による打ち切り (CLOSE_DEADLINE) であること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_CLOSE_DEADLINE, entries[1].reason);
    EXPECT_EQ(1U, entries[1].discarded); // [確認_異常系] - 捨てた件数が 1 であること。

    // [確認_異常系] - スレッドが recorder の資源を解放していること (条件変数 2 個の破棄)。
    EXPECT_EQ(2, condvar_disposes.load());

    // [確認_異常系] - 切り離した後のスレッドが、診断出力へ出力していないこと。
    EXPECT_EQ(logs_after_close, log_count());
}

// ライブラリへの参照を保持するスレッドを作成できない場合に、警告を残してトレースのスレッドを切り離すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-074; uuid=6a23265e-07fe-47f2-98c3-8aeb786b4b06
TEST_F(TraceRecorderTest, CloseDetach_FallsBackWhenHoldingThreadCannotBeCreated)
{
    // Arrange
    write_config(out_dir);                        // [状態] - 記録を有効にする専用ファイルを作成する。
    frozen_ns.store(500 * kNanosecondsPerSecond); // [状態] - 単調時計を 500 秒で止める。
    frozen.store(1);

    // [状態] - recorder を作成する。
    // [状態確認] - potr_internal_trace_recorder_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, create());
    close_gate();    // [状態] - パケットの記録の書き込みを止める。
    record(1U, 10U); // [状態] - 通番 1 の記録を渡し、その書き込みが止まるまで待つ。

    // [状態確認] - 通番 1 の記録の書き込みが止まること。
    ASSERT_TRUE(wait_until([this] { return blocked_writes.load() == 1; }));

    // [状態] - cplat_thread_create_holding_module() が CPLAT_ERR_UNKNOWN を返すようにする。
    fail_holding_create.store(1);

    // [状態] - close() が書き出しの待機と終了の待機に入るたびに、単調時計を 1 秒進めるスレッドを用意する。
    const int64_t waits_before = condvar_waits.load();
    bool waited = false;
    std::thread helper([&] { waited = pass_close_seconds(waits_before, 2, false); });

    // Pre-Assert

    // Act
    close(); // [手順] - 書き込みを止めたまま potr_internal_trace_recorder_close() を呼び出す。
    helper.join();
    int warnings = count_logs(CPLAT_TRACE_LEVEL_WARNING, "cannot hold the library");
    int64_t detaches_after_close = detaches.load();
    open_gate(); // [手順] - 書き込みを再開させ、スレッドが recorder の資源を解放するまで待つ。
    bool freed = wait_until([this] { return condvar_disposes.load() == 2; });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    // Assert
    EXPECT_TRUE(waited); // [確認_異常系] - close() が、書き出しの待機と終了の待機に入ったこと。

    // [確認_異常系] - ライブラリへの参照を保持するスレッドの作成を 1 回試みていること。
    EXPECT_EQ(1, holding_creates.load());
    EXPECT_EQ(1, warnings);             // [確認_異常系] - 参照を保持できないことを WARNING で診断出力に残すこと。
    EXPECT_EQ(1, detaches_after_close); // [確認_異常系] - トレースのスレッドを切り離していること。
    EXPECT_TRUE(freed);              // [確認_異常系] - 書き込みが戻った後に、スレッドが recorder の資源を解放すること。
    EXPECT_EQ(0, joins_done.load()); // [確認_異常系] - スレッドの終了を待っていないこと。
}

#if defined(PLATFORM_LINUX)
// 切り離したスレッドが書き込みの中で止まったままでも、プロセスの終了がそれを待たず、最後の完全な記録まで読めることを確認する。
// potr-req: id=POTR-TRACE-CONS-001; uuid=ecbbc0ec-f375-4ade-9873-19df2f0249ce
TEST_F(TraceRecorderTest, ProcessExit_DoesNotWaitForDetachedThread)
{
    // Arrange
    write_config(out_dir); // [状態] - 記録を有効にする専用ファイルを作成する。

    // Pre-Assert

    // Act
    // [手順] - 子プロセスで、通番 1 を書き出した後に書き込みを止め、通番 2、3 を渡して recorder を閉じ、終了する。
    pid_t child = fork();
    if (child == 0)
    {
        /* 子プロセスでは期待の失敗を報告できないため、終了コードで伝える。 */
        if (create() != POTR_OK)
        {
            _exit(10);
        }

        record(1U, 10U);

        if (!wait_until([this] { return write_lengths().size() == 1U; }))
        {
            _exit(11);
        }

        close_gate();
        record(2U, 10U);

        if (!wait_until([this] { return blocked_writes.load() == 1; }))
        {
            _exit(12);
        }

        record(3U, 10U);
        close();

        if (detaches.load() != 1)
        {
            _exit(13);
        }

        _exit(0);
    }

    ASSERT_GT(child, 0); // [状態確認] - 子プロセスを作成できること。
    int status = -1;
    pid_t waited = 0;

    // [手順] - 子プロセスの終了を待つ (recorder を閉じる 2 秒を含めて、最長 10 秒)。
    bool exited = wait_until(
        [&]
        {
            waited = waitpid(child, &status, WNOHANG);
            return waited != 0;
        });
    if (!exited)
    {
        (void)kill(child, SIGKILL);
        (void)waitpid(child, &status, 0);
    }

    // Assert
    EXPECT_TRUE(exited);            // [確認_正常系] - 子プロセスが終了すること。
    EXPECT_EQ(child, waited);       // [確認_正常系] - 終了したのが、作成した子プロセスであること。
    EXPECT_TRUE(WIFEXITED(status)); // [確認_正常系] - シグナルではなく、自分で終了したこと。

    // [確認_正常系] - スレッドを切り離して recorder を閉じ、終了コード 0 で終了したこと。
    EXPECT_EQ(0, WEXITSTATUS(status));

    // [確認_正常系] - 記録ファイルを読み出せて、止める前に書いた通番 1 だけが残っていること (通番 2、3 は失われる)。
    EXPECT_EQ((std::vector<uint32_t>{1U}), packet_seqs(read_only_file(out_dir)));
}
#endif /* PLATFORM_LINUX */
