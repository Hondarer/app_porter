/**
 *******************************************************************************
 *  @file           porterTraceSuppressTest.cc
 *  @brief          通信記録の書き出しの遅れによる、送出の抑制、相手への要求、再開の結合テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/24
 *  @version        1.0.0
 *
 *  1 つのプロセスで複数の局を開き、局ごとの記録ファイルへの書き込みを mock_cplat で待たせます。\n
 *  記録に使うメモリの上限は最小の 1 MiB とし、1,000 バイトのメッセージの全文を記録します。
 *  1 件の記録は約 1.2 KB であり、約 700 件で抑制が始まります。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <cplat/base/platform.h>

#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <porter.h>
#include <porter_test_clock.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <porter/potr_context.h>
#include <porter/potr_handle.h>
#include <porter/protocol/packet.h>
#include <porter/trace/trace_format.h>
#include <porter/trace/trace_record.h>
#include <porter/trace/trace_recorder.h>

#include <cplat/crt/file.h>
#include <cplat/crt/string.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <mutex>
#include <ostream>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace testing;

namespace
{
constexpr size_t kStations = 3U;
constexpr int64_t kServiceId = 7601;
constexpr size_t kMessageSize = 1000U;

/* 抑制が始まる件数 (約 700) に、送信の途中の件数の上限を加えても十分に余る件数。 */
constexpr uint32_t kMessages = 2000U;

/* 受信より先行して送る件数の上限。送信キュー (1,024 件) を満杯にしないため、POTR_ERR_FULL は抑制だけで起きる。 */
constexpr uint32_t kMaxOutstanding = 128U;
constexpr int64_t kSteadyMs = 300;

/* 抑制が始まった後に、止めた時計を 1 回の待機で進める時間の上限。2 回の合計でも、停滞 (1 秒) にならない。 */
constexpr int64_t kHeldAdvanceMs = 400;
const char *const kGroupAddresses[kStations] = {"127.0.31.1", "127.0.32.1", "127.0.33.1"};

/* 記録ファイルへの書き込みの扱い。 */
enum write_gate
{
    WRITE_GATE_OPEN = 0,    /* 待たせない */
    WRITE_GATE_TRICKLE = 1, /* 1 回の書き込みを 400 ミリ秒待たせる。停滞 (1 秒) にはならない */
    WRITE_GATE_CLOSED = 2   /* 開くまで待たせる */
};

/* 記録に起こす異常。 */
enum recording_failure
{
    RECORDING_FAILURE_NONE = 0,
    RECORDING_FAILURE_CONFIG_BROKEN = 1,       /* サービスを開くときの設定が壊れている */
    RECORDING_FAILURE_CONFIG_BROKEN_LATER = 2, /* 実行中に設定が壊れる */
    RECORDING_FAILURE_CREATE = 3,              /* 記録ファイルを作成できない */
    RECORDING_FAILURE_WRITE = 4,               /* 記録ファイルに書き込めない */
    RECORDING_FAILURE_CLOSE = 5                /* 記録ファイルを閉じられない */
};

/* 1 局の状態。s_mutex で保護する。 */
struct Station
{
    int gate = WRITE_GATE_OPEN;
    int connected = 0;
    int disconnected = 0;
    int trace_requests = 0; /* 届いた、通信記録を理由に含む抑制の要求の数 */
    int closed_files = 0;   /* 閉じた記録ファイルの数 */
    int _pad = 0;
    int other_flow = 0;              /* 届いた、抑制の要求と解除以外のフロー制御パケットの数 */
    uint32_t drop_from = UINT32_MAX; /* この番号以上のメッセージを運ぶ DATA を捨てる */
    potr_peer_id last_peer = POTR_PEER_NA;
    std::vector<uint32_t> received; /* 届いたメッセージの番号 */
};

std::mutex s_mutex;
std::condition_variable s_changed;
Station s_stations[kStations];
std::map<cplat_socket, size_t> s_sockets;     /* ソケットを開いた局 */
std::map<const cplat_file *, size_t> s_files; /* 記録ファイルを開いた局 */
std::set<std::thread::id> s_writer_threads;   /* 記録ファイルへ書き込んだスレッド */
std::set<std::thread::id> s_flow_threads;     /* フロー制御パケットを送ったスレッド */
int s_sent_trace_requests = 0;                /* 送った、通信記録を理由に含む抑制の要求の数 */
size_t s_opening = 0U;                        /* いま開いている局 */

template <size_t Index> void on_event(int64_t, potr_peer_id peer_id, potr_event event, const void *data, size_t size)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    Station &station = s_stations[Index];

    if (event == POTR_EVENT_DATA)
    {
        uint32_t number = UINT32_MAX;

        if (size == kMessageSize)
        {
            std::memcpy(&number, data, sizeof(number));
        }

        station.received.push_back(number);
    }
    else if (event == POTR_EVENT_CONNECTED)
    {
        station.connected++;
        station.last_peer = peer_id;
    }
    else if (event == POTR_EVENT_DISCONNECTED)
    {
        station.disconnected++;
    }

    s_changed.notify_all();
}

const potr_recv_fn kCallbacks[kStations] = {on_event<0U>, on_event<1U>, on_event<2U>};

bool wait_for(const std::function<bool()> &condition, int64_t timeout_ms = 20000)
{
    std::unique_lock<std::mutex> lock(s_mutex);

    return s_changed.wait_for(lock, std::chrono::milliseconds(timeout_ms), condition);
}

Station snapshot(size_t index)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    return s_stations[index];
}

void set_gate(size_t index, int gate)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    s_stations[index].gate = gate;
    s_changed.notify_all();
}

bool is_raw(potr_type type)
{
    return type == POTR_TYPE_UNICAST_RAW || type == POTR_TYPE_MULTICAST_RAW || type == POTR_TYPE_BROADCAST_RAW ||
           type == POTR_TYPE_UNICAST_RAW_GROUP;
}

bool is_oneway(potr_type type)
{
    return type == POTR_TYPE_UNICAST || type == POTR_TYPE_MULTICAST || type == POTR_TYPE_BROADCAST ||
           type == POTR_TYPE_UNICAST_RAW || type == POTR_TYPE_MULTICAST_RAW || type == POTR_TYPE_BROADCAST_RAW ||
           type == POTR_TYPE_TCP;
}

std::vector<uint32_t> numbers_until(uint32_t count)
{
    std::vector<uint32_t> numbers(count);

    for (uint32_t i = 0U; i < count; i++)
    {
        numbers[i] = i;
    }

    return numbers;
}

/** 通信種別と、OS の受信バッファーに基づく送出上限を使うかの組み合わせです。 */
struct SuppressCase
{
    const char *name;
    potr_type type;
    int use_send_limit;
};

void PrintTo(const SuppressCase &, std::ostream *);
void PrintTo(const SuppressCase &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", use_send_limit: " << p.use_send_limit;
}

/* 記録ファイルから読み取った、集計の記録と再送の印の件数。 */
struct TraceContents
{
    uint64_t dropped = 0U;
    uint64_t retransmitted = 0U;
    uint64_t packets = 0U;
    int64_t last_reason = 0;
};

uint64_t read_le(const std::vector<uint8_t> &data, size_t offset, size_t size)
{
    uint64_t value = 0U;

    for (size_t i = 0U; i < size; i++)
    {
        value |= static_cast<uint64_t>(data[offset + i]) << (8U * i);
    }

    return value;
}
} // namespace

// 1 つのプロセスで複数の局を開き、局ごとに記録ファイルへの書き込みを待たせる fixture。
class porterTraceSuppressFixture : public Test
{
  protected:
    // [サブ手順 名前=porterTraceSuppressFixture.SetUp]
    void SetUp() override
    {
        std::string test_name = UnitTest::GetInstance()->current_test_info()->name();

        {
            std::lock_guard<std::mutex> lock(s_mutex);

            for (Station &station : s_stations)
            {
                station = Station{};
            }

            s_sockets.clear();
            s_files.clear();
            s_writer_threads.clear();
            s_flow_threads.clear();
            s_sent_trace_requests = 0;
        }

        // [状態] - 局ごとのトレース設定ファイルと、記録ファイルの出力先を、テストごとの作業ディレクトリに用意する。
        std::replace(test_name.begin(), test_name.end(), '/', '_');
        root = std::filesystem::absolute("tmp_ts_" + test_name);
        std::filesystem::remove_all(root);
        std::filesystem::create_directories(root);
        clock.install(mock_cplat); // [状態] - porter が読む単調時計を、テストから止められるようにする。

        // [状態] - cplat_net_local_ipv4_addresses() から、unicast_raw_group の局のアドレスを返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_net_local_ipv4_addresses(_, _, _))
            .WillByDefault(
                [](uint32_t *addresses, size_t capacity, size_t *count)
                {
                    *count = kStations;
                    for (size_t i = 0U; addresses != nullptr && i < (std::min)(capacity, kStations); i++)
                    {
                        (void)cplat_ipv4_parse(kGroupAddresses[i], &addresses[i]);
                    }
                    return CPLAT_OK;
                });

        // [状態] - cplat_socket_open() から、開いた局を記録して実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
            .WillByDefault(
                [](cplat_socket_kind kind, cplat_socket *out, cplat_error *detail)
                {
                    const int ret = delegate_real_cplat_socket_open(kind, out, detail);
                    std::lock_guard<std::mutex> lock(s_mutex);
                    if (ret == CPLAT_OK && kind == CPLAT_SOCKET_UDP)
                    {
                        s_sockets[*out] = s_opening;
                    }
                    return ret;
                });

        // [状態] - cplat_socket_recvfrom() から、届いたフロー制御パケットを数え、指定した番号以上のメッセージを運ぶ DATA を捨てて返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_recvfrom(_, _, _, _, _, _)).WillByDefault(receive_datagram);

        // [状態] - cplat_socket_watch_sendto() から、フロー制御パケットを送ったスレッドを記録して実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_sendto(_, _, _, _, _, _))
            .WillByDefault(
                [](cplat_socket_watch *watch, const void *buf, size_t size, const cplat_ipv4_endpoint *endpoint,
                   size_t *sent, cplat_error *detail)
                {
                    note_flow_control_thread(buf, size);
                    return delegate_real_cplat_socket_watch_sendto(watch, buf, size, endpoint, sent, detail);
                });

        // [状態] - cplat_socket_watch_send() から、フロー制御パケットを送ったスレッドを記録して実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_send(_, _, _, _, _))
            .WillByDefault(
                [](cplat_socket_watch *watch, const void *buf, size_t size, size_t *sent, cplat_error *detail)
                {
                    note_flow_control_thread(buf, size);
                    return delegate_real_cplat_socket_watch_send(watch, buf, size, sent, detail);
                });

        // [状態] - cplat_file_open() から、記録ファイルを開いた局を記録して実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_file_open(_, _, _, _))
            .WillByDefault(
                [this](cplat_file *file, const char *path, int flags, cplat_error *detail)
                {
                    const std::string text(path);
                    if (flags != CPLAT_FILE_OPEN_READ && text.find("porter-trace-") != std::string::npos)
                    {
                        std::lock_guard<std::mutex> lock(s_mutex);
                        for (size_t i = 0U; i < kStations; i++)
                        {
                            if (text.find("station" + std::to_string(i)) != std::string::npos)
                            {
                                s_files[file] = i;
                            }
                        }
                        if (failure == RECORDING_FAILURE_CREATE)
                        {
                            injected++;
                            cplat_error_clear(detail);
                            return CPLAT_ERR_UNSUPPORTED;
                        }
                    }
                    return delegate_real_cplat_file_open(file, path, flags, detail);
                });

        // [状態] - cplat_file_write() から、局の指定に従って待った後に、実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_file_write(_, _, _, _))
            .WillByDefault(
                [this](cplat_file *file, const void *data, size_t size, cplat_error *detail)
                {
                    if (failure == RECORDING_FAILURE_WRITE && size > POTR_TRACE_FORMAT_SUMMARY_BLOCK_SIZE)
                    {
                        injected++;
                        cplat_error_clear(detail);
                        return CPLAT_ERR_UNKNOWN;
                    }
                    {
                        std::unique_lock<std::mutex> lock(s_mutex);
                        const auto found = s_files.find(file);
                        if (found != s_files.end())
                        {
                            s_writer_threads.insert(std::this_thread::get_id());
                            const Station &station = s_stations[found->second];
                            if (station.gate == WRITE_GATE_TRICKLE)
                            {
                                (void)s_changed.wait_for(lock, std::chrono::milliseconds(400),
                                                         [&station] { return station.gate == WRITE_GATE_OPEN; });
                            }
                            s_changed.wait(lock, [&station] { return station.gate != WRITE_GATE_CLOSED; });
                        }
                    }
                    return delegate_real_cplat_file_write(file, data, size, detail);
                });

        // [状態] - cplat_file_close() から、実関数で閉じた後に、異常の指定がある場合は失敗を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_file_close(_, _))
            .WillByDefault(
                [this](cplat_file *file, cplat_error *detail)
                {
                    const int ret = delegate_real_cplat_file_close(file, detail);
                    std::lock_guard<std::mutex> lock(s_mutex);
                    const auto found = s_files.find(file);
                    if (found != s_files.end())
                    {
                        s_stations[found->second].closed_files++;
                        s_changed.notify_all();
                        if (failure == RECORDING_FAILURE_CLOSE)
                        {
                            injected++;
                            return CPLAT_ERR_UNKNOWN;
                        }
                    }
                    return ret;
                });
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterTraceSuppressFixture.TearDown]
    void TearDown() override
    {
        for (size_t i = 0U; i < kStations; i++)
        {
            set_gate(i, WRITE_GATE_OPEN);
        }

        for (potr_context *&handle : handles)
        {
            if (handle != nullptr)
            {
                (void)potr_service_close(handle);
                handle = nullptr;
            }
        }

        std::filesystem::remove_all(root);
    }
    // [サブ手順終了]

    /* フロー制御パケットの本文が、通信記録を理由に含む抑制の要求であるかを返す。 */
    static bool is_trace_request(const uint8_t *payload, size_t payload_size)
    {
        return payload_size == POTR_FLOW_CONTROL_PAYLOAD_SIZE && payload[0] == POTR_FLOW_CONTROL_STATE_SUPPRESS &&
               (payload[POTR_FLOW_CTRL_OFF_REASONS] & POTR_FLOW_CONTROL_REASON_TRACE) != 0U;
    }

    /* 送る内容の先頭がフロー制御パケットであれば、呼び出したスレッドと、通信記録を理由に含む抑制の要求の数を記録する。 */
    static void note_flow_control_thread(const void *buf, size_t size)
    {
        const uint8_t *bytes = static_cast<const uint8_t *>(buf);

        if (size >= POTR_PACKET_HEADER_SIZE &&
            (((static_cast<uint32_t>(bytes[POTR_PACKET_FLAGS_OFFSET]) << 8U) | bytes[POTR_PACKET_FLAGS_OFFSET + 1U]) &
             POTR_FLAG_FLOW_CONTROL) != 0U)
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_flow_threads.insert(std::this_thread::get_id());

            if (is_trace_request(bytes + POTR_PACKET_HEADER_SIZE, size - POTR_PACKET_HEADER_SIZE))
            {
                s_sent_trace_requests++;
                s_changed.notify_all();
            }
        }
    }

    static int receive_datagram(cplat_socket sock, void *buf, size_t size, cplat_ipv4_endpoint *peer, size_t *received,
                                cplat_error *detail)
    {
        for (;;)
        {
            const int ret = delegate_real_cplat_socket_recvfrom(sock, buf, size, peer, received, detail);
            const uint8_t *bytes = static_cast<const uint8_t *>(buf);

            if (ret != CPLAT_OK || *received < POTR_PACKET_HEADER_SIZE)
            {
                return ret;
            }

            std::lock_guard<std::mutex> lock(s_mutex);
            const auto owner = s_sockets.find(sock);
            if (owner == s_sockets.end())
            {
                return ret;
            }

            Station &station = s_stations[owner->second];
            const uint32_t flags =
                (static_cast<uint32_t>(bytes[POTR_PACKET_FLAGS_OFFSET]) << 8U) | bytes[POTR_PACKET_FLAGS_OFFSET + 1U];
            const uint8_t *payload = bytes + POTR_PACKET_HEADER_SIZE;
            const size_t payload_size = *received - POTR_PACKET_HEADER_SIZE;
            if ((flags & POTR_FLAG_FLOW_CONTROL) != 0U && payload_size >= 1U)
            {
                if (payload[0] != POTR_FLOW_CONTROL_STATE_SUPPRESS && payload[0] != POTR_FLOW_CONTROL_STATE_RESUME)
                {
                    station.other_flow++;
                }
                else if (is_trace_request(payload, payload_size))
                {
                    station.trace_requests++;
                }

                s_changed.notify_all();
            }

            // 1 個の DATA は、1,000 バイトのメッセージを 1 件だけ運ぶ。番号は、エレメントのヘッダー (6 バイト) の後にある。
            if ((flags & POTR_FLAG_DATA) != 0U && payload_size >= POTR_PAYLOAD_ELEM_HDR_SIZE + sizeof(uint32_t))
            {
                uint32_t number;
                std::memcpy(&number, payload + POTR_PAYLOAD_ELEM_HDR_SIZE, sizeof(number));

                if (number >= station.drop_from)
                {
                    continue;
                }
            }

            return ret;
        }
    }

    // [サブ手順 名前=porterTraceSuppressFixture.preparePorts]
    void preparePorts()
    {
        // [状態] - 局が使うポートを allocateTestPorts() で 3 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(3U, ports));

        // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
        // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
        ASSERT_TRUE(porter_test_start_error_trace());
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterTraceSuppressFixture.openStation]
    // index の局を開く。局 0 は送信者、サーバー、または 1 人目のメンバーとする。traced が 1 の局だけが通信を記録する。
    void openStation(size_t index, const SuppressCase &param, int traced)
    {
        potr_global_config global = {};
        potr_service_def service = {};
        potr_member_def members[kStations] = {};
        potr_role role = POTR_ROLE_RECEIVER;
        potr_recv_fn callback = kCallbacks[index];
        const char *trace_file = nullptr;
        uint32_t member_id = 0U;
        const std::filesystem::path trace_path = root / ("station" + std::to_string(index) + ".trace.jsonc");
        const std::filesystem::path output = root / ("station" + std::to_string(index));
        const std::string trace_text = trace_path.string();

        std::filesystem::create_directories(output);

        if (index == 0U)
        {
            role = POTR_ROLE_SENDER;

            if (is_oneway(param.type))
            {
                callback = nullptr;
            }
        }

        if (traced != 0)
        {
            trace_file = trace_text.c_str();

            // [状態] - 記録に使うメモリの上限を 1 MiB とし、全文を記録するトレース設定ファイルを用意する。
            std::ofstream stream(trace_path, std::ios::binary | std::ios::trunc);

            if (failure == RECORDING_FAILURE_CONFIG_BROKEN)
            {
                stream << "{ broken ";
                injected++;
            }

            stream << R"({ ")" << kServiceId << R"(": { "verbosity": "full", "buffer_limit": 1048576, "output_dir": ")"
                   << output.generic_string() << R"(" } })";
        }

        porter_test_init_global_time_settings(global);
        porter_test_init_service_time_settings(service);
        global.window_size = 256U;
        global.max_payload = 1376U;
        global.max_message_size = 65535U;
        global.send_queue_depth = 1024U;
        global.udp_health_interval = porter_test_time_setting_ms(100U);
        global.udp_health_timeout = porter_test_time_setting_ms(10000U);
        global.tcp_health_interval = porter_test_time_setting_ms(100U);
        global.tcp_health_timeout = porter_test_time_setting_ms(10000U);
        global.close_timeout = porter_test_time_setting_ms(10000U);

        if (param.use_send_limit == 0)
        {
            global.flow_control_receive_buffer_percent = POTR_FLOW_CONTROL_DISABLED;
        }

        service.service_id = kServiceId;
        service.max_peers = 16U;
        service.type = param.type;
        cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
        cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");
        service.dst_port = ports[0];

        if (param.type == POTR_TYPE_MULTICAST || param.type == POTR_TYPE_MULTICAST_RAW)
        {
            cplat_strcpy(service.multicast_group, sizeof(service.multicast_group), "239.255.76.1");
        }

        if (param.type == POTR_TYPE_BROADCAST || param.type == POTR_TYPE_BROADCAST_RAW)
        {
            cplat_strcpy(service.broadcast_addr, sizeof(service.broadcast_addr), "127.255.255.255");
            service.dst_addr[0][0] = '\0';
        }

        if (param.type == POTR_TYPE_UNICAST_BIDIR_N1)
        {
            // 局 0 をサーバー、ほかの局をクライアントとする。クライアントは unicast_bidir の送信者として開く。
            role = POTR_ROLE_RECEIVER;

            if (index != 0U)
            {
                role = POTR_ROLE_SENDER;
                service.type = POTR_TYPE_UNICAST_BIDIR;
                service.src_port = ports[index];
            }
        }

        if (param.type == POTR_TYPE_UNICAST || param.type == POTR_TYPE_UNICAST_BIDIR)
        {
            service.src_port = ports[1];
        }

        if (param.type == POTR_TYPE_UNICAST_RAW_GROUP)
        {
            for (size_t i = 0U; i < kStations; i++)
            {
                members[i].member_id = static_cast<uint32_t>(i + 1U);
                members[i].addr[0] = kGroupAddresses[i];
            }

            service.src_addr[0][0] = '\0';
            service.dst_addr[0][0] = '\0';
            service.dst_port = 0U;
            service.port = ports[0];
            service.members = members;
            service.member_count = 2U;
            role = POTR_ROLE_MEMBER;
            member_id = static_cast<uint32_t>(index + 1U);
        }

        if (param.type == POTR_TYPE_TCP || param.type == POTR_TYPE_TCP_BIDIR)
        {
            service.src_addr[0][0] = '\0';

            if (index == 0U)
            {
                service.reconnect_interval = porter_test_time_setting_ms(100U);
            }
        }

        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_opening = index;
        }

        // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, role, member_id, nullptr, 0U, nullptr, 0U, callback,
                                             &handles[index], trace_file));
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterTraceSuppressFixture.openPair]
    // 局 0 と局 1 を開き、送信できる状態になるまで待つ。
    void openPair(const SuppressCase &param, int sender_traced, int receiver_traced)
    {
        const int traced[2] = {sender_traced, receiver_traced};
        size_t first = 1U;

        type = param.type;

        if (param.type == POTR_TYPE_UNICAST_BIDIR_N1)
        {
            first = 0U; // サーバーを先に開く。
        }

        // [状態] - 2 つの局を開く。
        // [サブ手順参照 名前=porterTraceSuppressFixture.openStation 回数=2]
        openStation(first, param, traced[first]);
        openStation(1U - first, param, traced[1U - first]);

        // [状態確認] - 受信側と、双方向の通信種別では送信側も、接続の通知を受けること。
        ASSERT_TRUE(wait_for(
            [&] { return s_stations[1].connected > 0 && (is_oneway(param.type) || s_stations[0].connected > 0); }));
    }
    // [サブ手順終了]

    /* 局 index のトレース設定ファイルを、text で置き換える。 */
    void write_text(size_t index, const std::string &text)
    {
        std::ofstream stream(root / ("station" + std::to_string(index) + ".trace.jsonc"),
                             std::ios::binary | std::ios::trunc);
        stream << text;
        injected++;
    }

    /* 番号 number のメッセージを 1 回送る。 */
    int send_once(uint32_t number, int flags = 0)
    {
        uint8_t message[kMessageSize] = {};
        potr_peer_id peer_id = POTR_PEER_NA;

        std::memcpy(message, &number, sizeof(number));

        if (type == POTR_TYPE_UNICAST_BIDIR_N1)
        {
            peer_id = snapshot(0U).last_peer;
        }
        else if (type == POTR_TYPE_UNICAST_RAW_GROUP)
        {
            peer_id = POTR_PEER_ALL;
        }

        return potr_service_send(handles[0], peer_id, message, sizeof(message), flags, nullptr);
    }

    /*
     * 別のスレッドで、番号の順に total 件を送り続ける。受信より max_outstanding 件を超えて先行しない。
     * 先行の上限に達している間は、送信 API を呼ばずに待つ。
     */
    void start_sending(uint64_t total)
    {
        sender = std::thread(
            [this, total]
            {
                while (accepted.load() < total && stop_sending.load() == 0)
                {
                    int ret;

                    if (!wait_for(
                            [this]
                            {
                                return accepted.load() < s_stations[1].received.size() + max_outstanding.load() ||
                                       stop_sending.load() != 0;
                            },
                            100))
                    {
                        continue;
                    }
                    ret = send_once(accepted.load());
                    if (ret == POTR_OK)
                    {
                        accepted++;
                    }
                    else if (ret == POTR_ERR_FULL)
                    {
                        full_count++;
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    }
                    else
                    {
                        send_error = ret;
                        return;
                    }
                }
            });
    }

    void finish_sending(bool stop = false)
    {
        if (stop)
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            stop_sending = 1;
            s_changed.notify_all();
        }

        if (sender.joinable())
        {
            sender.join();
        }
    }

    /* 局 1 の受信の件数が、kSteadyMs ミリ秒の間変わらない状態になるまで待ち、その件数を返す。全件が届いた場合も戻る。 */
    static uint32_t wait_until_steady(uint32_t total)
    {
        size_t count = snapshot(1U).received.size();

        while (count < total && wait_for([count] { return s_stations[1].received.size() != count; }, kSteadyMs))
        {
            count = snapshot(1U).received.size();
        }

        return static_cast<uint32_t>(count);
    }

    /* 送信側の局が、記録による抑制中であるかを返す。 */
    bool is_sender_suppressed() const
    {
        potr_context *context = nullptr;
        bool suppressed = false;

        if (potr_internal_handle_acquire(handles[0], &context) == POTR_OK)
        {
            suppressed = potr_internal_trace_recorder_holds_send(context->trace_recorder) != 0;
            potr_internal_handle_release(context);
        }

        return suppressed;
    }

    /*
     * 止めた時計を、合計が limit_ms に達するまで 10 ミリ秒ずつ進めながら、条件が成り立つまで、最長 20 秒待つ。
     * 条件を確かめてから進めるため、条件が成り立った後に進む時間は 10 ミリ秒以下である。
     */
    bool advance_until(const std::function<bool()> &condition, int64_t limit_ms)
    {
        constexpr int64_t kStepMs = 10;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);

        for (int64_t advanced = 0; !condition(); advanced += kStepMs)
        {
            if (std::chrono::steady_clock::now() >= deadline)
            {
                return false;
            }

            if (advanced < limit_ms)
            {
                clock.advance(kStepMs);
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(kStepMs));
        }

        return true;
    }

    // [サブ手順 名前=porterTraceSuppressFixture.holdSender]
    // 送信側の記録の書き出しと時計を止め、送信側を記録による抑制中にする。
    // 時計が止まっているため、書き出しが進まなくても停滞 (1 秒) にはならず、抑制は書き出しを再開させるまで続く。
    void holdSender()
    {
        clock.stop();                    // [手順] - porter が読む単調時計を止める。
        set_gate(0U, WRITE_GATE_CLOSED); // [手順] - 送信側の記録の書き出しを止める。
        start_sending(kMessages);        // [手順] - 別のスレッドで、2,000 件のメッセージを送り始める。

        // [手順] - 時計を進めながら、送信側が記録による抑制中になるまで待つ。
        // [状態確認] - advance_until() の戻り値が true であること。
        ASSERT_TRUE(advance_until([this] { return is_sender_suppressed(); }, INT64_MAX));
    }
    // [サブ手順終了]

    /* 局 index の記録ファイルを読む。読めない部分がある場合は、テストを失敗させる。 */
    TraceContents read_trace(size_t index) const
    {
        TraceContents contents;

        for (const auto &item : std::filesystem::directory_iterator(root / ("station" + std::to_string(index))))
        {
            std::ifstream stream(item.path(), std::ios::binary);
            const std::vector<uint8_t> data((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
            size_t offset = POTR_TRACE_FORMAT_FILE_HEADER_SIZE;

            while (offset < data.size())
            {
                const size_t header = offset + POTR_TRACE_FORMAT_BLOCK_HEAD_SIZE;

                if (data.size() - offset < POTR_TRACE_FORMAT_SUMMARY_BLOCK_SIZE)
                {
                    ADD_FAILURE() << "incomplete block at " << offset;
                    return contents;
                }

                const size_t block_size = static_cast<size_t>(read_le(data, offset + 4U, 4U));
                if (block_size < POTR_TRACE_FORMAT_SUMMARY_BLOCK_SIZE || block_size > data.size() - offset)
                {
                    ADD_FAILURE() << "invalid block at " << offset;
                    return contents;
                }

                if (data[header + 1U] == POTR_TRACE_FORMAT_KIND_SUMMARY)
                {
                    contents.dropped += read_le(data, header + 48U, 8U);
                    contents.last_reason = data[header + 4U];
                }
                else
                {
                    contents.packets++;

                    if ((read_le(data, header + 8U, 2U) & POTR_TRACE_RECORD_FLAG_RETRANSMIT) != 0U)
                    {
                        contents.retransmitted++;
                    }
                }

                offset += block_size;
            }
        }

        return contents;
    }

    // [サブ手順 名前=porterTraceSuppressFixture.closeStation]
    void closeStation(size_t index)
    {
        // [手順] - 局を閉じる。
        // [状態確認] - potr_service_close() の戻り値が POTR_OK であること。
        EXPECT_EQ(POTR_OK, potr_service_close(handles[index]));
        handles[index] = nullptr;
    }
    // [サブ手順終了]

    NiceMock<Mock_cplat> mock_cplat;
    porter_test_clock clock;
    std::filesystem::path root;
    std::vector<uint16_t> ports;
    std::thread sender;
    potr_context *handles[kStations] = {nullptr, nullptr, nullptr};
    potr_type type = POTR_TYPE_UNICAST;
    std::atomic<uint32_t> accepted{0U};   /* 送信 API が受け付けた件数 */
    std::atomic<uint32_t> full_count{0U}; /* POTR_ERR_FULL を受けた回数 */
    std::atomic<int> send_error{POTR_OK}; /* POTR_ERR_FULL 以外の失敗 */
    std::atomic<int> stop_sending{0};
    std::atomic<uint32_t> max_outstanding{kMaxOutstanding}; /* 受信より先行して受け付けさせる件数の上限 */
    int failure = RECORDING_FAILURE_NONE;                   /* 記録に起こす異常。局を開く前に設定する */
    std::atomic<int> injected{0};                           /* 記録に異常を起こした回数 */
};

class porterTraceSuppressReceiverTest : public porterTraceSuppressFixture, public WithParamInterface<SuppressCase>
{
};

// 受信側の記録の書き出しが遅れると送信側が止まり、書き出しが進むと再開し、欠落も切断もなくすべてのメッセージが届くことの確認
// potr-req: id=POTR-TRACE-FUNC-039; uuid=f48c5688-db77-4528-8493-f82bdf623cb2
// potr-req: id=POTR-TRACE-FUNC-041; uuid=9df99205-34e5-4f19-8b83-76031973088b
// potr-req: id=POTR-TRACE-FUNC-057; uuid=9b22636c-f5eb-410f-b8c6-f6c10b2610b6
TEST_P(porterTraceSuppressReceiverTest, delayed_trace_of_receiver_stops_and_resumes_sender)
{
    // Arrange
    // [サブ手順参照 名前=porterTraceSuppressFixture.SetUp]
    const SuppressCase &param = GetParam();

    // [サブ手順参照 名前=porterTraceSuppressFixture.preparePorts]
    preparePorts();

    // [サブ手順参照 名前=porterTraceSuppressFixture.openPair]
    openPair(param, 0, 1); // [状態] - 受信側だけが通信を記録する。

    // Pre-Assert

    // Act
    set_gate(1U, WRITE_GATE_TRICKLE); // [手順] - 受信側の記録の書き出しを遅らせる。
    start_sending(kMessages);         // [手順] - 別のスレッドで、2,000 件のメッセージを送り始める。

    // [手順] - 受信側が記録を理由とする抑制の要求を送り、UDP では要求が送信側に届くまで待つ。全件が届いた場合は待つのをやめる。
    const bool requested = wait_for(
        [&param]
        {
            return (s_sent_trace_requests > 0 &&
                    (param.type == POTR_TYPE_TCP_BIDIR || s_stations[0].trace_requests > 0)) ||
                   s_stations[1].received.size() >= kMessages;
        });

    // [手順] - 受信の件数が 300 ミリ秒の間変わらなくなるまで待つ。
    const uint32_t steady = wait_until_steady(kMessages);
    const Station while_stopped = snapshot(0U);
    set_gate(1U, WRITE_GATE_OPEN); // [手順] - 受信側の記録の書き出しを、遅らせない状態に戻す。
    const bool all_received = wait_for([] { return s_stations[1].received.size() >= kMessages; });
    finish_sending(!all_received);
    const Station receiver = snapshot(1U);
    const Station sender_station = snapshot(0U);

    // [サブ手順参照 名前=porterTraceSuppressFixture.closeStation]
    closeStation(1U);
    const TraceContents trace = read_trace(1U); // [手順] - 受信側を閉じ、記録ファイルを読む。

    // Assert
    EXPECT_TRUE(requested);       // [確認_正常系] - 抑制の要求を待つ wait_for() の戻り値が true であること。
    EXPECT_LT(steady, kMessages); // [確認_正常系] - 書き出しが遅れている間に、送信側の送出が止まること。

    if (param.type != POTR_TYPE_TCP_BIDIR)
    {
        // [確認_正常系] - UDP では、止まった時点で、記録を理由とする抑制の要求が送信側に届いていること。(確認 1 回)
        EXPECT_GT(while_stopped.trace_requests, 0);
    }

    if (param.type == POTR_TYPE_MULTICAST && param.use_send_limit == 0)
    {
        // [確認_正常系] - 送出上限を使わない multicast の受信者が、抑制の要求と解除以外のフロー制御パケットを送らないこと。(確認 1 回)
        EXPECT_EQ(0, sender_station.other_flow);
    }

    EXPECT_TRUE(all_received); // [確認_正常系] - 書き出しが進んだ後に、2,000 件がすべて届くこと。
    EXPECT_EQ(numbers_until(kMessages), receiver.received); // [確認_正常系] - 送った順に、重複なく届くこと。
    EXPECT_EQ(POTR_OK, send_error.load());                  // [確認_正常系] - 送信が失敗しないこと。
    EXPECT_EQ(0, receiver.disconnected);                    // [確認_正常系] - 受信側に切断の通知がないこと。
    EXPECT_EQ(0, sender_station.disconnected);              // [確認_正常系] - 送信側に切断の通知がないこと。
    EXPECT_EQ(0U, trace.dropped);                           // [確認_正常系] - 受信側の記録に欠落がないこと。

    // [確認_正常系] - 停滞とは扱わず、閉じるまで記録を続けていること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_CLOSED, trace.last_reason);
    std::vector<std::thread::id> both;
    std::set_intersection(s_writer_threads.begin(), s_writer_threads.end(), s_flow_threads.begin(),
                          s_flow_threads.end(), std::back_inserter(both));
    EXPECT_FALSE(s_writer_threads.empty()); // [確認_正常系] - 記録ファイルへ書き込んだスレッドがあること。
    EXPECT_FALSE(s_flow_threads.empty());   // [確認_正常系] - フロー制御パケットを送ったスレッドがあること。

    // [確認_正常系] - 記録ファイルへ書き込むスレッドが、フロー制御パケットを送っていないこと。
    EXPECT_TRUE(both.empty());
}
// [サブ手順参照 名前=porterTraceSuppressFixture.TearDown]

// 受信側の記録の書き出しが止まったままになると、記録だけを止めて相手への要求を解き、通信を続けることの確認
// potr-req: id=POTR-TRACE-FUNC-047; uuid=13933dcc-f7a1-467e-a5c5-5873e02ad5d9
// potr-req: id=POTR-TRACE-FUNC-050; uuid=0bbe8429-bcee-4fdd-a9db-a3a9bdf32b7d
// potr-req: id=POTR-TRACE-QUAL-002; uuid=2dcaf726-de2b-4d39-b02d-60269cd4d98c
TEST_P(porterTraceSuppressReceiverTest, stalled_trace_of_receiver_stops_only_recording)
{
    // Arrange
    // [サブ手順参照 名前=porterTraceSuppressFixture.SetUp]
    const SuppressCase &param = GetParam();

    // [サブ手順参照 名前=porterTraceSuppressFixture.preparePorts]
    preparePorts();

    // [サブ手順参照 名前=porterTraceSuppressFixture.openPair]
    openPair(param, 0, 1); // [状態] - 受信側だけが通信を記録する。

    // Pre-Assert

    // Act
    set_gate(1U, WRITE_GATE_CLOSED); // [手順] - 受信側の記録の書き出しを止める。
    start_sending(kMessages);        // [手順] - 別のスレッドで、2,000 件のメッセージを送り始める。

    // [手順] - 書き出しを止めたまま、すべてのメッセージが届くまで待つ。
    const bool all_received = wait_for([] { return s_stations[1].received.size() >= kMessages; });
    finish_sending(!all_received);
    const Station receiver = snapshot(1U);
    const Station sender_station = snapshot(0U);
    set_gate(1U, WRITE_GATE_OPEN); // [手順] - 書き出しを再開させ、受付済みの記録を書き終えてファイルを閉じるまで待つ。
    const bool flushed = wait_for([] { return s_stations[1].closed_files > 0; });

    // [サブ手順参照 名前=porterTraceSuppressFixture.closeStation]
    closeStation(1U);
    const TraceContents trace = read_trace(1U); // [手順] - 受信側を閉じ、記録ファイルを読む。

    // Assert
    EXPECT_TRUE(all_received); // [確認_正常系] - 書き出しが止まったままでも、2,000 件がすべて届くこと。
    EXPECT_EQ(numbers_until(kMessages), receiver.received); // [確認_正常系] - 送った順に、重複なく届くこと。
    EXPECT_EQ(0, receiver.disconnected);                    // [確認_正常系] - 受信側に切断の通知がないこと。
    EXPECT_EQ(0, sender_station.disconnected);              // [確認_正常系] - 送信側に切断の通知がないこと。
    EXPECT_TRUE(flushed);         // [確認_正常系] - サービスを閉じる前に、記録ファイルが閉じられること。
    EXPECT_GT(trace.packets, 0U); // [確認_正常系] - 受付済みの記録が、再開の後に書き出されること。
    EXPECT_GT(trace.dropped, 0U); // [確認_正常系] - 受付を止めた後のパケットが、欠落として数えられること。

    // [確認_正常系] - 末尾の集計の理由が、停滞による停止であること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_STALLED, trace.last_reason);
}
// [サブ手順参照 名前=porterTraceSuppressFixture.TearDown]

INSTANTIATE_TEST_SUITE_P(Receiver, porterTraceSuppressReceiverTest,
                         Values(SuppressCase{"unicast", POTR_TYPE_UNICAST, 1},
                                SuppressCase{"unicast_without_limit", POTR_TYPE_UNICAST, 0},
                                SuppressCase{"multicast", POTR_TYPE_MULTICAST, 1},
                                SuppressCase{"multicast_without_limit", POTR_TYPE_MULTICAST, 0},
                                SuppressCase{"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 1},
                                SuppressCase{"tcp_bidir", POTR_TYPE_TCP_BIDIR, 1}),
                         [](const TestParamInfo<SuppressCase> &param_info)
                         { return std::string(param_info.param.name); });

class porterTraceSuppressSenderTest : public porterTraceSuppressFixture, public WithParamInterface<SuppressCase>
{
};

// 送信側の記録の書き出しが遅れると、送信 API が POTR_ERR_FULL を返して送出が止まり、書き出しが進むと再開し、受信者を切断も除外もしないことの確認
// potr-req: id=POTR-TRACE-FUNC-039; uuid=f48c5688-db77-4528-8493-f82bdf623cb2
// potr-req: id=POTR-TRACE-FUNC-044; uuid=583c7d8e-2e5a-4a6a-831a-0d4380f49011
TEST_P(porterTraceSuppressSenderTest, delayed_trace_of_sender_stops_own_data)
{
    // Arrange
    // [サブ手順参照 名前=porterTraceSuppressFixture.SetUp]
    const SuppressCase &param = GetParam();

    // [サブ手順参照 名前=porterTraceSuppressFixture.preparePorts]
    preparePorts();

    // [サブ手順参照 名前=porterTraceSuppressFixture.openPair]
    openPair(param, 1, 0); // [状態] - 送信側だけが通信を記録する。

    // Pre-Assert

    // Act
    set_gate(0U, WRITE_GATE_TRICKLE); // [手順] - 送信側の記録の書き出しを遅らせる。
    start_sending(kMessages);         // [手順] - 別のスレッドで、2,000 件のメッセージを送り始める。

    // [手順] - 受信の件数が 300 ミリ秒の間変わらなくなるまで待つ。
    const uint32_t steady = wait_until_steady(kMessages);
    const uint32_t full_before = full_count.load();

    /*
     * 抑制が始まる前に先行の上限まで受け付けていると、送信 API を呼ばずに待っている。
     * 上限を 1 回分だけ広げ、必ず API を呼ばせる。送信キューの容量より小さいため、キューの満杯による POTR_ERR_FULL とは混同しない。
     */
    max_outstanding = 2U * kMaxOutstanding;

    // [手順] - 止まっている間に、送信 API が POTR_ERR_FULL を返すまで待つ。
    for (int i = 0; i < 10000 && full_count.load() == full_before; i++)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    const uint32_t full_after = full_count.load();
    set_gate(0U, WRITE_GATE_OPEN); // [手順] - 送信側の記録の書き出しを、遅らせない状態に戻す。
    const bool all_received = wait_for([] { return s_stations[1].received.size() >= kMessages; });
    finish_sending(!all_received);
    const Station receiver = snapshot(1U);
    const Station sender_station = snapshot(0U);

    // [サブ手順参照 名前=porterTraceSuppressFixture.closeStation]
    closeStation(0U);
    const TraceContents trace = read_trace(0U); // [手順] - 送信側を閉じ、記録ファイルを読む。

    // Assert
    EXPECT_LT(steady, kMessages); // [確認_正常系] - 書き出しが遅れている間に、送出が止まること。

    // [確認_正常系] - 止まっている間、送信キューに空きがあっても、待ち合わせを指定しない送信が POTR_ERR_FULL を返すこと。
    EXPECT_GT(full_after, full_before);
    EXPECT_TRUE(all_received); // [確認_正常系] - 書き出しが進んだ後に、2,000 件がすべて届くこと。
    EXPECT_EQ(numbers_until(kMessages), receiver.received); // [確認_正常系] - 送った順に、重複なく届くこと。
    EXPECT_EQ(POTR_OK, send_error.load());                  // [確認_正常系] - POTR_ERR_FULL 以外の失敗がないこと。
    EXPECT_EQ(0, receiver.disconnected);                    // [確認_正常系] - 受信側に切断の通知がないこと。
    EXPECT_EQ(0, sender_station.disconnected);              // [確認_正常系] - 送信側に切断の通知がないこと。
    EXPECT_EQ(0U, trace.dropped);                           // [確認_正常系] - 送信側の記録に欠落がないこと。

    // [確認_正常系] - 停滞とは扱わず、閉じるまで記録を続けていること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_CLOSED, trace.last_reason);
}
// [サブ手順参照 名前=porterTraceSuppressFixture.TearDown]

INSTANTIATE_TEST_SUITE_P(Sender, porterTraceSuppressSenderTest,
                         Values(SuppressCase{"unicast", POTR_TYPE_UNICAST, 1},
                                SuppressCase{"multicast", POTR_TYPE_MULTICAST, 1},
                                SuppressCase{"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 0},
                                SuppressCase{"tcp_bidir", POTR_TYPE_TCP_BIDIR, 1}),
                         [](const TestParamInfo<SuppressCase> &param_info)
                         { return std::string(param_info.param.name); });

class porterTraceSuppressTest : public porterTraceSuppressFixture
{
};

// 送信側の記録で新しい DATA を止めている間も、NACK による再送を続け、再送した DATA の記録に印が付くことの確認
// potr-req: id=POTR-TRACE-FUNC-042; uuid=2f8ab4a2-f128-4419-8765-eaabd05a9bb6
// potr-req: id=POTR-TRACE-FUNC-030; uuid=004c7294-d560-4636-8bb4-a8385560ee53
TEST_F(porterTraceSuppressTest, retransmission_continues_while_sender_is_suppressed)
{
    // Arrange
    // [サブ手順参照 名前=porterTraceSuppressFixture.SetUp]
    const uint32_t drop_from = 680U; // 抑制が始まるまでに送り終える番号のうち、まだ届いていないものを作る。
    const SuppressCase param = {"unicast", POTR_TYPE_UNICAST, 0};

    // [サブ手順参照 名前=porterTraceSuppressFixture.preparePorts]
    preparePorts();

    // [サブ手順参照 名前=porterTraceSuppressFixture.openPair]
    openPair(param, 1, 0); // [状態] - 送信側だけが通信を記録する。

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_stations[1].drop_from = drop_from;
    } // [状態] - 受信側は、番号 680 以上のメッセージを運ぶ DATA を捨てる。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=porterTraceSuppressFixture.holdSender]
    holdSender(); // [手順] - 送信側を記録による抑制中にする。

    // [手順] - 番号 680 の手前までのメッセージが届くまで待つ。
    const bool stopped = advance_until([=] { return snapshot(1U).received.size() >= drop_from; }, kHeldAdvanceMs);
    const size_t received_before = snapshot(1U).received.size();
    const uint32_t accepted_before = accepted.load();
    const int probe_before = send_once(accepted_before); // [手順] - 待ち合わせを指定せずに、1 件送る。

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_stations[1].drop_from = UINT32_MAX;
    } // [手順] - 受信側が DATA を捨てるのをやめる。

    // [手順] - 抑制を続けたまま、時計を進めながら、再送が届くまで待つ。
    const bool recovered = advance_until([=] { return snapshot(1U).received.size() > drop_from; }, kHeldAdvanceMs);
    const int probe_after = send_once(accepted_before); // [手順] - 再送が届いた時点で、もう 1 件送る。
    set_gate(0U, WRITE_GATE_OPEN);                      // [手順] - 書き出しを再開させ、抑制が解けるまで待つ。
    const bool released = advance_until([this] { return !is_sender_suppressed(); }, 0);
    clock.restart(); // [手順] - 時計を、止めた時刻から動かす。
    const bool all_received = wait_for([] { return s_stations[1].received.size() >= kMessages; });
    finish_sending(!all_received);
    const Station receiver = snapshot(1U);

    // [サブ手順参照 名前=porterTraceSuppressFixture.closeStation]
    closeStation(0U);
    const TraceContents trace = read_trace(0U); // [手順] - 送信側を閉じ、記録ファイルを読む。

    // Assert
    EXPECT_TRUE(stopped);                   // [確認_正常系] - 番号 680 の手前までのメッセージが届くこと。
    EXPECT_EQ(drop_from, received_before);  // [確認_正常系] - 番号 680 の手前で、受信が止まること。
    EXPECT_EQ(POTR_ERR_FULL, probe_before); // [確認_正常系] - 送信側が、記録による抑制中であること。
    EXPECT_TRUE(recovered);                 // [確認_正常系] - 抑制中に、再送した DATA が届くこと。
    EXPECT_EQ(POTR_ERR_FULL, probe_after);  // [確認_正常系] - 再送が届いた時点でも、抑制が続いていること。
    EXPECT_TRUE(released);                  // [確認_正常系] - 書き出しが進むと、抑制が解けること。
    EXPECT_TRUE(all_received);              // [確認_正常系] - 書き出しが進んだ後に、2,000 件がすべて届くこと。
    EXPECT_EQ(numbers_until(kMessages), receiver.received); // [確認_正常系] - 送った順に、重複なく届くこと。
    EXPECT_GT(trace.retransmitted, 0U); // [確認_正常系] - 再送した DATA の記録に、再送の印が付いていること。
}
// [サブ手順参照 名前=porterTraceSuppressFixture.TearDown]

// 記録の書き出しの停滞の後、受付済みの記録を書き終える前にサービスを閉じても、終了の理由が停滞のままであることの確認
// potr-req: id=POTR-TRACE-FUNC-049; uuid=97ae34f1-9f00-4095-8750-8443185e589b
TEST_F(porterTraceSuppressTest, stalled_reason_is_kept_when_closed_right_after_write_returns)
{
    // Arrange
    // [サブ手順参照 名前=porterTraceSuppressFixture.SetUp]
    const SuppressCase param = {"unicast", POTR_TYPE_UNICAST, 0};

    // [サブ手順参照 名前=porterTraceSuppressFixture.preparePorts]
    preparePorts();

    // [サブ手順参照 名前=porterTraceSuppressFixture.openPair]
    openPair(param, 0, 1); // [状態] - 受信側だけが通信を記録する。

    // Pre-Assert

    // Act
    set_gate(1U, WRITE_GATE_CLOSED); // [手順] - 受信側の記録の書き出しを止める。
    start_sending(kMessages);        // [手順] - 別のスレッドで、2,000 件のメッセージを送り始める。

    // [手順] - 書き出しを止めたまま、すべてのメッセージが届くまで待つ。
    const bool all_received = wait_for([] { return s_stations[1].received.size() >= kMessages; });
    finish_sending(!all_received);
    set_gate(1U, WRITE_GATE_OPEN); // [手順] - 書き出しを再開させ、書き終えるのを待たずに、受信側を閉じる。

    // [サブ手順参照 名前=porterTraceSuppressFixture.closeStation]
    closeStation(1U);
    const TraceContents trace = read_trace(1U); // [手順] - 記録ファイルを読む。

    // Assert
    EXPECT_TRUE(all_received);    // [確認_正常系] - 書き出しが止まったままでも、2,000 件がすべて届くこと。
    EXPECT_GT(trace.dropped, 0U); // [確認_正常系] - 受付を止めた後のパケットが、欠落として数えられること。

    // [確認_正常系] - 末尾の集計の理由が、停滞による停止であること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_STALLED, trace.last_reason);
}
// [サブ手順参照 名前=porterTraceSuppressFixture.TearDown]

// 記録による抑制中にサービスを閉じると、抑制を無視して、受け付けたメッセージをすべて送り終えることの確認
// potr-req: id=POTR-TRACE-FUNC-045; uuid=9d32ec9a-3216-41c7-8bfb-367d12ccc9b2
TEST_F(porterTraceSuppressTest, close_sends_accepted_messages_while_suppressed)
{
    // Arrange
    // [サブ手順参照 名前=porterTraceSuppressFixture.SetUp]
    const SuppressCase param = {"unicast", POTR_TYPE_UNICAST, 1};

    // [サブ手順参照 名前=porterTraceSuppressFixture.preparePorts]
    preparePorts();

    // [サブ手順参照 名前=porterTraceSuppressFixture.openPair]
    openPair(param, 1, 0); // [状態] - 送信側だけが通信を記録する。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=porterTraceSuppressFixture.holdSender]
    holdSender();         // [手順] - 送信側を記録による抑制中にする。
    finish_sending(true); // [手順] - 送信をやめる。
    const uint32_t accepted_total = accepted.load();
    int close_ret = POTR_ERR_UNKNOWN;

    // [手順] - 抑制を続けたまま、別のスレッドで送信側を閉じ、受け付けたメッセージがすべて届くまで待つ。
    std::thread closer([&] { close_ret = potr_service_close(handles[0]); });
    const bool all_received =
        advance_until([=] { return snapshot(1U).received.size() >= accepted_total; }, kHeldAdvanceMs);
    const Station receiver = snapshot(1U);
    set_gate(0U, WRITE_GATE_OPEN); // [手順] - 書き出しを再開させ、時計を止めた時刻から動かし、閉じる処理の終了を待つ。
    clock.restart();
    closer.join();
    handles[0] = nullptr;

    // Assert
    EXPECT_LT(accepted_total, kMessages); // [確認_正常系] - 書き出しが止まっている間に、送信の受け付けが止まること。

    // [確認_正常系] - 書き出しが止まったままで、受け付けたメッセージがすべて届くこと。(閉じる処理が、抑制の解除を待たないことの確認)
    EXPECT_TRUE(all_received);

    // [確認_正常系] - 送った順に、重複なく届くこと。
    EXPECT_EQ(numbers_until(accepted_total), receiver.received);
    EXPECT_EQ(POTR_OK, close_ret); // [確認_正常系] - potr_service_close() の戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=porterTraceSuppressFixture.TearDown]

class porterTraceSuppressRawTest : public porterTraceSuppressFixture, public WithParamInterface<SuppressCase>
{
};

// RAW モードでは、送信側と受信側の記録の書き出しが止まっていても、送出を抑制せず、相手への要求も送らないことの確認
// potr-req: id=POTR-TRACE-FUNC-046; uuid=804a174b-eba7-4fcd-a2f1-4171e69208cc
TEST_P(porterTraceSuppressRawTest, raw_mode_is_never_suppressed)
{
    // Arrange
    // [サブ手順参照 名前=porterTraceSuppressFixture.SetUp]
    const SuppressCase &param = GetParam();
    int failed = 0;

    // [サブ手順参照 名前=porterTraceSuppressFixture.preparePorts]
    preparePorts();

    // [サブ手順参照 名前=porterTraceSuppressFixture.openPair]
    openPair(param, 1, 1);           // [状態] - 送信側と受信側の両方が通信を記録する。
    ASSERT_TRUE(is_raw(param.type)); // [状態確認] - RAW モードの通信種別であること。

    // Pre-Assert

    // Act
    // [手順] - 両方の記録の書き出しを止める。
    set_gate(0U, WRITE_GATE_CLOSED);
    set_gate(1U, WRITE_GATE_CLOSED);

    for (uint32_t i = 0U; i < kMessages; i++)
    {
        failed += static_cast<int>(send_once(i, POTR_SEND_BLOCKING) != POTR_OK);
    } // [手順] - 完了を待つ指定で、2,000 件のメッセージを送る。(ループ 2,000 回)

    const Station sender_station = snapshot(0U);
    const Station receiver = snapshot(1U);
    set_gate(0U, WRITE_GATE_OPEN);
    set_gate(1U, WRITE_GATE_OPEN); // [手順] - 書き出しを再開させる。

    // [手順] - 両方の局を閉じ、送信側の記録ファイルを読む。
    // [サブ手順参照 名前=porterTraceSuppressFixture.closeStation 回数=2]
    closeStation(0U);
    closeStation(1U);
    const TraceContents trace = read_trace(0U);

    // Assert
    EXPECT_EQ(0, failed); // [確認_正常系] - 書き出しが止まったままで、すべての送信が成功すること。

    // [確認_正常系] - 送信側に、抑制の要求が届かないこと。
    EXPECT_EQ(0, sender_station.trace_requests + sender_station.other_flow);

    // [確認_正常系] - 受信側に、フロー制御パケットが届かないこと。
    EXPECT_EQ(0, receiver.trace_requests + receiver.other_flow);
    EXPECT_GT(trace.dropped, 0U); // [確認_正常系] - 空きに収まらない記録が、欠落として数えられること。

    // [確認_正常系] - 停滞とは扱わず、閉じるまで記録を続けていること。
    EXPECT_EQ(POTR_TRACE_SUMMARY_REASON_CLOSED, trace.last_reason);
}
// [サブ手順参照 名前=porterTraceSuppressFixture.TearDown]

INSTANTIATE_TEST_SUITE_P(Raw, porterTraceSuppressRawTest,
                         Values(SuppressCase{"unicast_raw", POTR_TYPE_UNICAST_RAW, 0},
                                SuppressCase{"multicast_raw", POTR_TYPE_MULTICAST_RAW, 0},
                                SuppressCase{"broadcast_raw", POTR_TYPE_BROADCAST_RAW, 0},
                                SuppressCase{"unicast_raw_group", POTR_TYPE_UNICAST_RAW_GROUP, 0}),
                         [](const TestParamInfo<SuppressCase> &param_info)
                         { return std::string(param_info.param.name); });

/** 記録の異常の種類です。 */
struct FailureCase
{
    const char *name;
    int failure; /* recording_failure の値 */
    int _pad;    /**< 8 [byte] アラインメント用の明示パディング。 */
};

void PrintTo(const FailureCase &, std::ostream *);
void PrintTo(const FailureCase &p, std::ostream *os)
{
    *os << "name: " << p.name;
}

class porterTraceFailureTest : public porterTraceSuppressFixture, public WithParamInterface<FailureCase>
{
};

// 設定の失敗、記録の停止、出力障害、終了の失敗のどれが起きても、通信の戻り値、イベント、届くデータが変わらないことの確認
// potr-req: id=POTR-TRACE-QUAL-006; uuid=b9a5dcfe-4ea3-4cc2-9ed9-9e316a8b5cc7
TEST_P(porterTraceFailureTest, trace_failure_is_not_visible_to_application)
{
    // Arrange
    // [サブ手順参照 名前=porterTraceSuppressFixture.SetUp]
    const uint32_t messages = 50U;
    const SuppressCase param = {"unicast_bidir", POTR_TYPE_UNICAST_BIDIR, 1};
    int failed = 0;
    failure = GetParam().failure; // [状態] - 記録の異常の種類を設定する。

    // [サブ手順参照 名前=porterTraceSuppressFixture.preparePorts]
    preparePorts();

    // Pre-Assert

    // Act
    // [手順] - 両方の局が通信を記録する構成で、2 つの局を開く。
    // [サブ手順参照 名前=porterTraceSuppressFixture.openPair]
    openPair(param, 1, 1);

    if (failure == RECORDING_FAILURE_CONFIG_BROKEN_LATER)
    {
        // [手順] - 実行中に、両方のトレース設定ファイルを壊す。
        write_text(0U, "{");
        write_text(1U, "{");
    }

    // [手順] - 完了を待つ指定で、50 件のメッセージを送る。設定を壊した場合は、猶予の 5 秒をまたぐよう 150 ミリ秒ずつ空ける。(ループ 50 回)
    for (uint32_t i = 0U; i < messages; i++)
    {
        failed += static_cast<int>(send_once(i, POTR_SEND_BLOCKING) != POTR_OK);

        if (failure == RECORDING_FAILURE_CONFIG_BROKEN_LATER)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
        }
    }

    const bool all_received = wait_for([=] { return s_stations[1].received.size() >= messages; });
    const Station sender_station = snapshot(0U);
    const Station receiver = snapshot(1U);

    // [手順] - 両方の局を閉じる。
    // [サブ手順参照 名前=porterTraceSuppressFixture.closeStation 回数=2]
    closeStation(0U);
    closeStation(1U);

    // Assert
    EXPECT_GT(injected.load(), 0); // [確認_異常系] - 記録の異常が起きていること。
    EXPECT_EQ(0, failed);          // [確認_正常系] - 送信の戻り値が、すべて POTR_OK であること。
    EXPECT_TRUE(all_received);     // [確認_正常系] - 50 件がすべて届くこと。
    EXPECT_EQ(numbers_until(messages), receiver.received); // [確認_正常系] - 送った順に、重複なく届くこと。
    EXPECT_EQ(1, sender_station.connected);                // [確認_正常系] - 送信側の接続の通知が 1 回だけであること。
    EXPECT_EQ(1, receiver.connected);                      // [確認_正常系] - 受信側の接続の通知が 1 回だけであること。
    EXPECT_EQ(0, sender_station.disconnected);             // [確認_正常系] - 送信側に切断の通知がないこと。
    EXPECT_EQ(0, receiver.disconnected);                   // [確認_正常系] - 受信側に切断の通知がないこと。
}
// [サブ手順参照 名前=porterTraceSuppressFixture.TearDown]

INSTANTIATE_TEST_SUITE_P(Failure, porterTraceFailureTest,
                         Values(FailureCase{"config_broken_at_open", RECORDING_FAILURE_CONFIG_BROKEN, 0},
                                FailureCase{"config_broken_later", RECORDING_FAILURE_CONFIG_BROKEN_LATER, 0},
                                FailureCase{"file_creation", RECORDING_FAILURE_CREATE, 0},
                                FailureCase{"write", RECORDING_FAILURE_WRITE, 0},
                                FailureCase{"close", RECORDING_FAILURE_CLOSE, 0}),
                         [](const TestParamInfo<FailureCase> &param_info)
                         { return std::string(param_info.param.name); });
