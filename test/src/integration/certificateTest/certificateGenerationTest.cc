#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
    #include <cplat/base/windows_sdk.h>
#endif
#include <testfw.h>
#include <mock_openssl.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <porter_test_udp_relay.h>
#include <porter/potr_context.h>
#include <porter/potr_handle.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <ostream>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include "certificate_test_support.h"

namespace
{

using counter_value = std::pair<uint64_t, uint64_t>;

/** 鍵の世代の境界 (2^23 の倍数) と、送出番号の一巡の境界 (2^96) です。 */
constexpr uint64_t kGenerationBoundary = UINT64_C(5) << 23;
constexpr uint64_t kWrapBoundaryHigh = UINT64_C(1) << 32;
constexpr size_t kMessageCount = 10U;

/** パケットを保護する方式です。 */
enum class generation_mode
{
    plain,      /**< 暗号化しない。 */
    psk,        /**< 事前共有鍵方式。 */
    certificate /**< 証明書方式。 */
};

/** 通信種別、保護の方式、またぐ境界の組です。 */
struct generation_case
{
    const char *name;
    potr_type type;
    generation_mode mode;
    int wraps; /**< 2^96 をまたぐなら 1、2^23 の倍数をまたぐなら 0。 */
    int _pad;
};

void PrintTo(const generation_case &, std::ostream *);
void PrintTo(const generation_case &value, std::ostream *output)
{
    *output << "name: " << value.name << ", type: " << static_cast<int>(value.type)
            << ", mode: " << static_cast<int>(value.mode) << ", wraps: " << value.wraps;
}

/** 1 局に届いた通知です。s_mutex で保護します。 */
struct station_log
{
    std::vector<std::string> data;
    potr_peer_id last_peer = POTR_PEER_NA;
    int64_t connected = 0;
    int64_t disconnected = 0;
};

std::mutex s_mutex;
std::condition_variable s_changed;
station_log s_logs[2];

template <size_t Index> void record_event(int64_t, potr_peer_id peer, potr_event event, const void *data, size_t size)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    station_log &log = s_logs[Index];

    if (event == POTR_EVENT_DATA)
    {
        log.data.emplace_back(static_cast<const char *>(data), size);
        log.last_peer = peer;
    }
    else if (event == POTR_EVENT_CONNECTED)
    {
        log.connected++;
    }
    else if (event == POTR_EVENT_DISCONNECTED)
    {
        log.disconnected++;
    }

    s_changed.notify_all();
}

const potr_recv_fn kRecorders[2] = {record_event<0U>, record_event<1U>};

bool wait_for(const std::function<bool()> &condition, int64_t timeout_ms = 20000)
{
    std::unique_lock<std::mutex> lock(s_mutex);

    return s_changed.wait_for(lock, std::chrono::milliseconds(timeout_ms), condition);
}

station_log snapshot(size_t index)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    return s_logs[index];
}

uint64_t read_be(const uint8_t *bytes, size_t size)
{
    uint64_t value = 0U;

    for (size_t i = 0U; i < size; i++)
    {
        value = (value << 8U) | bytes[i];
    }

    return value;
}

/**
 * 境界をまたぐ間の、2 局の間のデータグラムを観測し、向きごとに 1 個目の DATA と、境界より前の番号の NACK を捨てます。
 * 捨てることで、再送の要求と再送のどちらも、境界より後の番号で行わせます。
 */
class boundary_filter
{
  public:
    struct side
    {
        std::set<counter_value> counters; /**< ヘッダーに載った送出番号。 */
        size_t packets = 0U;
        size_t before = 0U;      /**< 境界の直前の番号のパケットの数。 */
        size_t after = 0U;       /**< 境界以後の番号のパケットの数。 */
        size_t resent = 0U;      /**< 捨てた DATA の再送を渡した数。 */
        size_t nack_passed = 0U; /**< 境界以後の番号の NACK を渡した数。 */
        uint64_t lost_seq = 0U;
        int has_lost = 0;
        int has_started = 0; /**< 境界の直前の番号のパケットを観測したか。 */
    };

    void arm(counter_value start)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        start_ = start;
        is_armed_ = 1;
    }
    side get(size_t direction)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return sides_[direction];
    }
    bool pass(size_t direction, const uint8_t *wire, size_t size)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        side &current = sides_[direction];

        if (is_armed_ == 0 || size < POTR_PACKET_HEADER_SIZE)
        {
            return true;
        }

        const uint64_t flags = read_be(wire + POTR_PKT_OFF_FLAGS, POTR_PKT_SIZE_FLAGS);
        const uint64_t seq = read_be(wire + POTR_PKT_OFF_SEQ_NUM, POTR_PKT_SIZE_SEQ_NUM);
        const counter_value counter = {read_be(wire + POTR_PKT_OFF_TX_COUNTER_HIGH, POTR_PKT_SIZE_TX_COUNTER_HIGH),
                                       read_be(wire + POTR_PKT_OFF_TX_COUNTER, POTR_PKT_SIZE_TX_COUNTER)};
        const bool is_before = (counter == start_);

        /* 番号を進める前に送られたパケットは、数えずに渡す。 */
        current.has_started = (is_before || current.has_started != 0) ? 1 : 0;
        if (current.has_started == 0)
        {
            return true;
        }

        current.counters.insert(counter);
        current.packets++;
        current.before += is_before ? 1U : 0U;
        current.after += is_before ? 0U : 1U;

        if ((flags & POTR_FLAG_DATA) != 0U)
        {
            if (current.has_lost == 0)
            {
                current.has_lost = 1;
                current.lost_seq = seq;
                return false;
            }

            current.resent += (seq == current.lost_seq) ? 1U : 0U;
        }

        if ((flags & POTR_FLAG_NACK) != 0U)
        {
            if (is_before)
            {
                return false;
            }

            current.nack_passed++;
        }

        return true;
    }

  private:
    std::mutex mutex_;
    side sides_[2];
    counter_value start_ = {0U, 0U};
    int64_t is_armed_ = 0;
};

/** サービスの内部の状態を、参照を取得した状態で処理します。 */
void with_context(potr_context *handle, const std::function<void(potr_context &)> &action)
{
    potr_context *context = nullptr;

    if (potr_internal_handle_acquire(handle, &context) == POTR_OK)
    {
        action(*context);
        potr_internal_handle_release(context);
    }
}

/** N 対 1 のサーバーは相手ごとの、ほかの局はサービスに 1 つの送出の状態を返します。 */
potr_internal_tx_session &tx_session_of(potr_context &context)
{
    for (int i = 0; context.peers != nullptr && i < context.max_peers; i++)
    {
        if (context.peers[i].active != 0)
        {
            return context.peers[i].tx_session;
        }
    }

    return context.tx_session;
}

/** 次の送出に使う完全な番号を設定します。番号の確保と同じロックを取ります。 */
void set_next_counter(potr_context *handle, counter_value next)
{
    with_context(handle,
                 [&](potr_context &context)
                 {
                     potr_internal_tx_session &session = tx_session_of(context);
                     int32_t expected = 0;
                     while (cplat_atomic_compare_exchange_i32(&session.counter_lock, &expected, 1,
                                                              CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
                     {
                         expected = 0;
                         std::this_thread::yield();
                     }
                     session.next_counter_hi = next.first;
                     session.next_counter_lo = next.second;
                     cplat_atomic_store_i32(&session.counter_lock, 0, CPLAT_MEMORY_ORDER_RELEASE);
                 });
}

/** 相手から受け取った最大の完全な番号を返します。片方向の送信役では、受信報告と NACK の送信者の番号です。 */
counter_value highest_received(potr_context *handle)
{
    counter_value highest = {0U, 0U};

    with_context(handle,
                 [&](potr_context &context)
                 {
                     const potr_internal_replay_window *window = &context.replay_window;
                     if (context.peers_mutex != nullptr)
                     {
                         cplat_local_lock_lock(context.peers_mutex, cplat_timespan_infinity());
                     }
                     cplat_local_lock_lock(context.callback_mutex, cplat_timespan_infinity());
                     for (int i = 0; context.peers != nullptr && i < context.max_peers; i++)
                     {
                         if (context.peers[i].active != 0)
                         {
                             window = &context.peers[i].replay_window;
                         }
                     }
                     if (context.peers == nullptr && context.receivers != nullptr)
                     {
                         window = &context.receivers->replay_window;
                     }
                     highest = {window->highest.hi, window->highest.lo};
                     cplat_local_lock_unlock(context.callback_mutex);
                     if (context.peers_mutex != nullptr)
                     {
                         cplat_local_lock_unlock(context.peers_mutex);
                     }
                 });

    return highest;
}

uint64_t connection_generation(potr_context *handle)
{
    uint64_t generation = 0U;

    with_context(handle, [&](potr_context &context) { generation = context.tcp_conn_generation[0]; });

    return generation;
}

bool is_tcp(potr_type type)
{
    return type == POTR_TYPE_TCP || type == POTR_TYPE_TCP_BIDIR;
}

bool is_two_way(potr_type type)
{
    return type == POTR_TYPE_UNICAST_BIDIR || type == POTR_TYPE_UNICAST_BIDIR_N1 || type == POTR_TYPE_TCP_BIDIR;
}

/** 証明書方式の定義を、param の保護の方式へ替えます。 */
void apply_mode(potr_service_def &definition, generation_mode mode)
{
    if (mode == generation_mode::certificate)
    {
        return;
    }

    definition.auth = POTR_AUTH_PSK;
    definition.cert_file = nullptr;
    definition.key_file = nullptr;
    definition.ca_file = nullptr;
    definition.peer_names = nullptr;
    definition.peer_name_count = 0U;

    if (mode == generation_mode::psk)
    {
        definition.encrypt_enabled = 1;
        std::memset(definition.encrypt_key, 0x5A, sizeof(definition.encrypt_key));
    }
}

} // namespace

class certificateGenerationTest : public testing::TestWithParam<generation_case>
{
};

// 鍵の世代と送出番号の一巡の境界をまたいで、DATA、再送、再送の要求、受信報告を送受信しても、切断、peer_id、TCP の接続が変わらないことの確認 (AC-28)
TEST_P(certificateGenerationTest, crossing_boundary_is_not_visible_to_application)
{
    // Arrange
    testing::NiceMock<Mock_openssl> mock_openssl;
    const generation_case &param = GetParam();
    const bool uses_relay = !is_tcp(param.type) && param.type != POTR_TYPE_MULTICAST;
    const bool two_way = is_two_way(param.type);
    const counter_value boundary =
        (param.wraps != 0) ? counter_value{kWrapBoundaryHigh, 0U} : counter_value{0U, kGenerationBoundary};
    const counter_value start = (param.wraps != 0) ? counter_value{kWrapBoundaryHigh - 1U, UINT64_MAX}
                                                   : counter_value{0U, kGenerationBoundary - 1U};
    const counter_value near_boundary = {start.first, start.second - 1000U};
    potr_global_config global = global_configuration();
    global.udp_health_interval = porter_test_time_setting_ms(100U);
    global.udp_health_timeout = porter_test_time_setting_ms(20000U);
    global.tcp_health_timeout = porter_test_time_setting_ms(20000U);

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_logs[0] = station_log{};
        s_logs[1] = station_log{};
    }

    std::vector<uint16_t> ports;

    // [状態] - 2 局と中継役が使うポートを allocateTestPorts() で 4 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(4U, ports));

    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    const size_t receiver_port = uses_relay ? 3U : 1U;
    certificate_configuration sender(param.type, 0, "server", "client", ports[1], ports[0]);
    certificate_configuration receiver(param.type, 0, "client", "server", ports[receiver_port],
                                       ports[uses_relay ? 2U : 0U]);

    if (param.type == POTR_TYPE_UNICAST_BIDIR_N1)
    {
        sender.definition.type = POTR_TYPE_UNICAST_BIDIR;
    }

    apply_mode(sender.definition, param.mode);
    apply_mode(receiver.definition, param.mode);
    boundary_filter filter;
    porter_test_udp_relay relay(ports);

    if (uses_relay)
    {
        // [状態] - UDP のユニキャストでは、2 局の間に、パケットを観測して一部を捨てる中継役を置く。
        // [状態確認] - relay.start() の戻り値が true であること。
        ASSERT_TRUE(relay.start([&](porter_test_udp_relay::direction direction, const uint8_t *wire, size_t size)
                                { return filter.pass(static_cast<size_t>(direction), wire, size); }));
    }

    service_handle stations[2];

    // [状態] - param の種別と保護の方式で、受信側と送信側のサービスを開く。
    // [状態確認] - 受信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &receiver.definition, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr,
                                         0U, kRecorders[1], &stations[1].value, nullptr));

    // [状態確認] - 送信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &sender.definition, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         two_way ? kRecorders[0] : nullptr, &stations[0].value, nullptr));
    const auto peer_for = [&](size_t from)
    { return (param.type == POTR_TYPE_UNICAST_BIDIR_N1 && from == 1U) ? POTR_PEER_ALL : POTR_PEER_NA; };
    const auto has_last = [&](size_t to, const std::string &text)
    { return !s_logs[to].data.empty() && s_logs[to].data.back() == text; };

    // [状態] - from の局から、接続と鍵の確立を待つために、相手に届くまで繰り返して送るラムダ send_until_arrival() を用意する。
    const auto send_until_arrival = [&](size_t from, const std::string &text)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        bool arrived = false;
        while (!arrived && std::chrono::steady_clock::now() < deadline)
        {
            (void)potr_service_send(stations[from].value, peer_for(from), text.data(), text.size(), POTR_SEND_BLOCKING,
                                    nullptr);
            arrived = wait_for([&] { return has_last(1U - from, text); }, 50);
        }

        return arrived;
    };

    // [状態] - from の局から 1 回だけ送り、相手に届くまで待つラムダ send_once() を用意する。
    const auto send_once = [&](size_t from, const std::string &text)
    {
        return potr_service_send(stations[from].value, peer_for(from), text.data(), text.size(), POTR_SEND_BLOCKING,
                                 nullptr) == POTR_OK &&
               wait_for([&] { return has_last(1U - from, text); });
    };
    const size_t direction_count = two_way ? 2U : 1U;
    for (size_t from = 0U; from < direction_count; from++)
    {
        // [状態確認] - 接続と鍵の確立を待って送った "warm" が届くこと。
        ASSERT_TRUE(send_until_arrival(from, "warm"));

        // [状態確認] - 送り直した "warm" がすべて届いた後に、"sync" が届くこと。
        ASSERT_TRUE(send_once(from, "sync"));
    }

    // 受信側は、最大の番号に最も近い値へ復元するため、境界をまたぐ前に、境界の近くの番号を受け入れさせておく。
    // [状態] - 双方の送出番号を境界の 1,000 個手前に進め、その番号のパケットを相手が受け入れた状態にする。
    for (service_handle &station : stations)
    {
        set_next_counter(station.value, near_boundary);
    }

    for (size_t from = 0U; from < direction_count; from++)
    {
        ASSERT_TRUE(send_once(from, "near")); // [状態確認] - 境界の近くの番号で送った "near" が届くこと。
    }

    // [状態] - 双方が、指定した番号以上のパケット (片方向の UDP の送信側では受信報告) を受け入れるまで待つラムダ wait_for_highest() を用意する。
    const auto wait_for_highest = [&](const counter_value &expected_counter)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);

        // 片方向の TCP は、受信側からの受信報告がないため、受信側だけを確かめる。暗号化しない場合は、番号を記録しない。
        const bool checks_sender = !is_tcp(param.type) || two_way;
        bool is_reached = param.mode == generation_mode::plain;
        while (!is_reached && std::chrono::steady_clock::now() < deadline)
        {
            is_reached = highest_received(stations[1].value) >= expected_counter &&
                         (!checks_sender || highest_received(stations[0].value) >= expected_counter);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        return is_reached;
    };
    ASSERT_TRUE(wait_for_highest(near_boundary)); // [状態確認] - wait_for_highest() の戻り値が true であること。
    const station_log before[2] = {snapshot(0U), snapshot(1U)};
    const uint64_t generations_before[2] = {connection_generation(stations[0].value),
                                            connection_generation(stations[1].value)};
    std::vector<std::string> expected[2] = {before[0].data, before[1].data};
    std::vector<int> send_rets;

    // Pre-Assert

    // Act
    filter.arm({start.first & UINT32_MAX, start.second});

    for (service_handle &station : stations)
    {
        set_next_counter(station.value, start); // [手順] - 双方の送出番号を、境界の直前に進める。
    }

    for (size_t n = 0U; n < kMessageCount; n++)
    {
        for (size_t from = 0U; from < direction_count; from++)
        {
            const std::string text = "m" + std::to_string(n);
            const potr_peer_id peer =
                (param.type == POTR_TYPE_UNICAST_BIDIR_N1 && from == 1U) ? before[1].last_peer : POTR_PEER_NA;

            // [手順] - 送れる向きのそれぞれで、10 件ずつ交互に potr_service_send() を呼び出す。中継役は、向きごとに 1 個目の DATA を捨てる。
            send_rets.push_back(
                potr_service_send(stations[from].value, peer, text.data(), text.size(), POTR_SEND_BLOCKING, nullptr));
            expected[1U - from].push_back(text);
        }
    }

    const bool arrived = wait_for(
        [&] { return s_logs[0].data.size() >= expected[0].size() && s_logs[1].data.size() >= expected[1].size(); });

    // [手順] - 双方が、境界以後の番号のパケットを受け入れるまで待機する。
    const bool all_crossed = wait_for_highest(boundary);
    const station_log after[2] = {snapshot(0U), snapshot(1U)};

    // Assert
    // [確認_正常系 回数=PARAM] - すべての potr_service_send() の戻り値が POTR_OK であること。
    EXPECT_EQ(std::vector<int>(kMessageCount * direction_count, POTR_OK), send_rets);
    EXPECT_TRUE(arrived);     // [確認_正常系 回数=PARAM] - arrived が true であること。
    EXPECT_TRUE(all_crossed); // [確認_正常系 回数=PARAM] - all_crossed が true であること。

    for (size_t i = 0U; i < 2U; i++)
    {
        // [確認_正常系 回数=PARAM*2] - 通知されたデータの列が、相手が送った順と一致すること。
        EXPECT_EQ(expected[i], after[i].data);

        // [確認_正常系 回数=PARAM*2] - 接続の通知の件数が、境界の前から変わらないこと。
        EXPECT_EQ(before[i].connected, after[i].connected);

        // [確認_正常系 回数=PARAM*2] - 切断の通知の件数が、境界の前から変わらないこと。
        EXPECT_EQ(before[i].disconnected, after[i].disconnected);

        // [確認_正常系 回数=PARAM*2] - データとともに通知された peer_id が、境界の前から変わらないこと。
        EXPECT_EQ(before[i].last_peer, after[i].last_peer);

        // [確認_正常系 回数=PARAM*2] - TCP の接続の世代の番号が、境界の前から変わらないこと。(UDP では 0 のままであることの確認)
        EXPECT_EQ(generations_before[i], connection_generation(stations[i].value));
    }

    if (uses_relay)
    {
        for (size_t i = 0U; i < 2U; i++)
        {
            const boundary_filter::side side = filter.get(i);

            // [確認_正常系 回数=15*2] - 送出番号の種類の数が、送出したパケットの数と一致すること。(再送と制御パケットも別の番号で送ることの確認)
            EXPECT_EQ(side.packets, side.counters.size());
            EXPECT_EQ(1U, side.before); // [確認_正常系 回数=15*2] - 境界の直前の番号のパケットが 1 個であること。
            EXPECT_LE(1U, side.after);  // [確認_正常系 回数=15*2] - 境界以後の番号のパケットが 1 個以上であること。
        }

        for (size_t from = 0U; from < direction_count; from++)
        {
            // [確認_正常系 回数=25] - 失われた DATA を、境界以後の番号で再送したこと。
            EXPECT_LE(1U, filter.get(from).resent);

            // [確認_正常系 回数=25] - 再送の要求を、境界以後の番号で送ったこと。
            EXPECT_LE(1U, filter.get(1U - from).nack_passed);
        }
    }

    // Cleanup
    for (service_handle &station : stations)
    {
        (void)potr_service_close(station.value);
        station.value = nullptr;
    }

    relay.stop();
}

INSTANTIATE_TEST_SUITE_P(
    boundaries, certificateGenerationTest,
    testing::Values(
        generation_case{"unicast_plain_wrap", POTR_TYPE_UNICAST, generation_mode::plain, 1, 0},
        generation_case{"unicast_bidir_plain_wrap", POTR_TYPE_UNICAST_BIDIR, generation_mode::plain, 1, 0},
        generation_case{"unicast_bidir_n1_plain_wrap", POTR_TYPE_UNICAST_BIDIR_N1, generation_mode::plain, 1, 0},
        generation_case{"multicast_plain_wrap", POTR_TYPE_MULTICAST, generation_mode::plain, 1, 0},
        generation_case{"tcp_plain_wrap", POTR_TYPE_TCP, generation_mode::plain, 1, 0},
        generation_case{"tcp_bidir_plain_wrap", POTR_TYPE_TCP_BIDIR, generation_mode::plain, 1, 0},
        generation_case{"unicast_psk_generation", POTR_TYPE_UNICAST, generation_mode::psk, 0, 0},
        generation_case{"unicast_psk_wrap", POTR_TYPE_UNICAST, generation_mode::psk, 1, 0},
        generation_case{"unicast_bidir_psk_generation", POTR_TYPE_UNICAST_BIDIR, generation_mode::psk, 0, 0},
        generation_case{"unicast_bidir_psk_wrap", POTR_TYPE_UNICAST_BIDIR, generation_mode::psk, 1, 0},
        generation_case{"unicast_bidir_n1_psk_generation", POTR_TYPE_UNICAST_BIDIR_N1, generation_mode::psk, 0, 0},
        generation_case{"unicast_bidir_n1_psk_wrap", POTR_TYPE_UNICAST_BIDIR_N1, generation_mode::psk, 1, 0},
        generation_case{"multicast_psk_generation", POTR_TYPE_MULTICAST, generation_mode::psk, 0, 0},
        generation_case{"multicast_psk_wrap", POTR_TYPE_MULTICAST, generation_mode::psk, 1, 0},
        generation_case{"tcp_psk_generation", POTR_TYPE_TCP, generation_mode::psk, 0, 0},
        generation_case{"tcp_psk_wrap", POTR_TYPE_TCP, generation_mode::psk, 1, 0},
        generation_case{"tcp_bidir_psk_generation", POTR_TYPE_TCP_BIDIR, generation_mode::psk, 0, 0},
        generation_case{"tcp_bidir_psk_wrap", POTR_TYPE_TCP_BIDIR, generation_mode::psk, 1, 0},
        generation_case{"unicast_certificate_generation", POTR_TYPE_UNICAST, generation_mode::certificate, 0, 0},
        generation_case{"unicast_certificate_wrap", POTR_TYPE_UNICAST, generation_mode::certificate, 1, 0},
        generation_case{"unicast_bidir_certificate_generation", POTR_TYPE_UNICAST_BIDIR, generation_mode::certificate,
                        0, 0},
        generation_case{"unicast_bidir_certificate_wrap", POTR_TYPE_UNICAST_BIDIR, generation_mode::certificate, 1, 0},
        generation_case{"unicast_bidir_n1_certificate_generation", POTR_TYPE_UNICAST_BIDIR_N1,
                        generation_mode::certificate, 0, 0},
        generation_case{"unicast_bidir_n1_certificate_wrap", POTR_TYPE_UNICAST_BIDIR_N1, generation_mode::certificate,
                        1, 0},
        generation_case{"multicast_certificate_generation", POTR_TYPE_MULTICAST, generation_mode::certificate, 0, 0},
        generation_case{"multicast_certificate_wrap", POTR_TYPE_MULTICAST, generation_mode::certificate, 1, 0},
        generation_case{"tcp_certificate_generation", POTR_TYPE_TCP, generation_mode::certificate, 0, 0},
        generation_case{"tcp_certificate_wrap", POTR_TYPE_TCP, generation_mode::certificate, 1, 0},
        generation_case{"tcp_bidir_certificate_generation", POTR_TYPE_TCP_BIDIR, generation_mode::certificate, 0, 0},
        generation_case{"tcp_bidir_certificate_wrap", POTR_TYPE_TCP_BIDIR, generation_mode::certificate, 1, 0}),
    [](const testing::TestParamInfo<generation_case> &param_info) { return std::string(param_info.param.name); });
