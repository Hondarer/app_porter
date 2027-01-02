#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
    #include <cplat/base/windows_sdk.h>
#endif
#include <testfw.h>
#include <mock_openssl.h>
#include <mock_cplat.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <cplat/trace/tracer.h>
#include <porter.h>
#include <porter_test_clock.h>
#include <porter_test_helper.h>
#include <porter/potr_context.h>
#include <porter/potr_handle.h>
#include <porter/protocol/packet.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <ostream>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include "certificate_test_support.h"

namespace
{

constexpr size_t kMaxReceivers = 4U;
constexpr int64_t kHealthTimeoutMs = 10000;
constexpr int64_t kSteppedTimeoutMs = 30000;    /**< テストが時計を進めて切らす場合の health_timeout。 */
constexpr int64_t kBeforeDeadlineMs = 20000;    /**< 期限の前まで時計を進める幅。 */
constexpr int64_t kPastDeadlineMs = 15000;      /**< 続けて期限の後まで時計を進める幅。 */
constexpr int64_t kSteppedPeriodMs = 60000;     /**< テストが時計を進めて到来させる場合の group_key_renew_interval。 */
constexpr int64_t kStepMs = 5000;               /**< 条件が成り立つまで時計を進める場合の、1 回の幅。 */
constexpr int64_t kKeyResendMs = 3000;          /**< KEY を送り直す間隔。kSteppedTimeoutMs の 10 分の 1。 */
constexpr uint32_t kGroupAddress = 0xEFFF5648U; /**< 239.255.86.72。certificate_configuration の設定と同じ値。 */

/** 受信役が受け取った通知の記録です。 */
struct receiver_log
{
    std::vector<std::string> data; /**< 通知されたデータ。通知された順に並びます。 */
    size_t connected = 0U;         /**< 接続の通知の件数。 */
    size_t disconnected = 0U;      /**< 切断の通知の件数。 */
};

std::mutex s_mutex;
std::condition_variable s_changed;
receiver_log s_logs[kMaxReceivers];
std::vector<std::string> s_traces; /**< WARNING 以上の診断ログ。 */

template <size_t Index> void record_event(int64_t, potr_peer_id, potr_event event, const void *data, size_t size)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    s_logs[Index].connected += (event == POTR_EVENT_CONNECTED) ? 1U : 0U;
    s_logs[Index].disconnected += (event == POTR_EVENT_DISCONNECTED) ? 1U : 0U;

    if (event == POTR_EVENT_DATA)
    {
        s_logs[Index].data.emplace_back(static_cast<const char *>(data), size);
    }

    s_changed.notify_all();
}

const potr_recv_fn kRecorders[kMaxReceivers] = {record_event<0U>, record_event<1U>, record_event<2U>, record_event<3U>};

void record_trace(cplat_tracer_hook_entry *previous, cplat_tracer *tracer, cplat_trace_level level,
                  const cplat_utc_time *timestamp, const char *message, void *)
{
    if (level == CPLAT_TRACE_LEVEL_WARNING || level == CPLAT_TRACE_LEVEL_ERROR)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_traces.emplace_back(message);
    }

    cplat_tracer_call_next_hook(previous, tracer, level, timestamp, message);
}

receiver_log snapshot(size_t index)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    return s_logs[index];
}

bool has_trace(const std::string &text)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    for (const std::string &trace : s_traces)
    {
        if (trace.find(text) != std::string::npos)
        {
            return true;
        }
    }

    return false;
}

bool wait_for(const std::function<bool()> &condition, int64_t timeout_ms = 10000)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);

    while (!condition())
    {
        if (std::chrono::steady_clock::now() >= deadline)
        {
            return false;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }

    return true;
}

/** 差し替えられる失効リストのファイル。破棄するときに削除します。 */
class revocation_file
{
  public:
    revocation_file(std::filesystem::path directory, const std::string &name)
        : directory_(std::move(directory)),
          path_(
              std::filesystem::temp_directory_path() /
              ("porter-renew-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".pem"))
    {
        replace(name);
        text_ = path_.string();
    }

    ~revocation_file()
    {
        remove();
    }

    revocation_file(const revocation_file &) = delete;
    revocation_file &operator=(const revocation_file &) = delete;

    void replace(const std::string &name) const
    {
        std::filesystem::copy_file(directory_ / name, path_, std::filesystem::copy_options::overwrite_existing);
    }

    void remove() const
    {
        std::error_code error;

        std::filesystem::remove(path_, error);
    }

    const char *c_str() const
    {
        return text_.c_str();
    }

  private:
    std::filesystem::path directory_;
    std::filesystem::path path_;
    std::string text_;
};

/**
 * 1 つの PC の上で、1 台の送信役と複数の受信役の間のデータグラムを中継します。
 * 送信役が共通の宛先へ送ったパケットは、すべての受信役へ渡します。
 * 送信役からは、受信役ごとに別のポートに見えます。渡すかどうかは、データグラムごとに試験が決めます。
 *
 *   送信役 (sender_port) -> 共通の宛先 (group_port) -> 中継役 (relay_ports[i]) -> 受信役 i (receiver_ports[i])
 *   送信役 (sender_port) <-> 中継役 (relay_ports[i]) <-> 受信役 i (receiver_ports[i])
 */
class multicast_relay
{
  public:
    /** データグラムを渡す場合は true を返す関数。引数は、受信役の番号、送信役へ向かうか、パケットのフラグ、鍵の番号です。 */
    using filter = std::function<bool(size_t, bool, uint32_t, uint8_t)>;

    /** ports は、送信役、共通の宛先、中継役 (受信役の最大数)、受信役 (受信役の最大数) の順に並べます。 */
    explicit multicast_relay(std::vector<uint16_t> ports) : ports_(std::move(ports)) {}

    multicast_relay(const multicast_relay &) = delete;
    multicast_relay &operator=(const multicast_relay &) = delete;

    ~multicast_relay()
    {
        stopping_.store(1);

        if (worker_.joinable())
        {
            worker_.join();
        }

        for (cplat_socket &socket : sockets_)
        {
            if (socket != CPLAT_INVALID_SOCKET)
            {
                cplat_socket_close(socket);
            }
        }
    }

    uint16_t sender_port() const
    {
        return ports_[0];
    }

    uint16_t group_port() const
    {
        return ports_[1];
    }

    uint16_t relay_port(size_t receiver) const
    {
        return ports_[2U + receiver];
    }

    uint16_t receiver_port(size_t receiver) const
    {
        return ports_[2U + kMaxReceivers + receiver];
    }

    /** 中継を始めます。開始できた場合は true を返します。 */
    bool start(filter pass)
    {
        pass_ = std::move(pass);

        if (!open_socket(CPLAT_IPV4_ADDR_ANY, group_port(), sockets_[0]) ||
            cplat_socket_join_multicast_group(sockets_[0], cplat_hton32(kGroupAddress), cplat_hton32(0x7F000001U),
                                              nullptr) != CPLAT_OK)
        {
            return false;
        }

        for (size_t i = 0U; i < kMaxReceivers; i++)
        {
            if (!open_socket(cplat_hton32(0x7F000001U), relay_port(i), sockets_[1U + i]))
            {
                return false;
            }
        }

        worker_ = std::thread(&multicast_relay::serve, this);

        return true;
    }

  private:
    static bool open_socket(uint32_t address, uint16_t port, cplat_socket &socket)
    {
        cplat_ipv4_endpoint endpoint = {};

        endpoint.address = address;
        endpoint.port = cplat_hton16(port);

        return cplat_socket_open(CPLAT_SOCKET_UDP, &socket, nullptr) == CPLAT_OK &&
               cplat_socket_bind(socket, &endpoint, nullptr) == CPLAT_OK &&
               cplat_socket_set_nonblocking(socket, 1, nullptr) == CPLAT_OK;
    }

    void forward(size_t receiver, bool is_to_sender, const std::vector<uint8_t> &buffer, size_t size)
    {
        cplat_ipv4_endpoint destination = {};
        size_t sent = 0U;

        if (size < POTR_PACKET_HEADER_SIZE ||
            !pass_(receiver, is_to_sender,
                   (static_cast<uint32_t>(buffer[POTR_PKT_OFF_FLAGS]) << 8U) | buffer[POTR_PKT_OFF_FLAGS + 1U],
                   buffer[POTR_PKT_OFF_KEY_NUMBER]))
        {
            return;
        }

        destination.address = cplat_hton32(0x7F000001U);
        destination.port = cplat_hton16(is_to_sender ? sender_port() : receiver_port(receiver));

        /* 渡せなかったデータグラムは、失われたものとして扱う。 */
        (void)cplat_socket_sendto(sockets_[1U + receiver], buffer.data(), size, &destination, &sent, nullptr);
    }

    void serve()
    {
        std::vector<uint8_t> buffer(65536U);

        while (stopping_.load() == 0)
        {
            unsigned char ready[1U + kMaxReceivers] = {};

            if (cplat_socket_wait_readable_multi(sockets_, 1U + kMaxReceivers, cplat_timespan{0, 10000000}, ready,
                                                 nullptr) != CPLAT_OK)
            {
                continue;
            }

            for (size_t i = 0U; i < 1U + kMaxReceivers; i++)
            {
                cplat_ipv4_endpoint source = {};
                size_t received = 0U;

                if (ready[i] == 0U || cplat_socket_recvfrom(sockets_[i], buffer.data(), buffer.size(), &source,
                                                            &received, nullptr) != CPLAT_OK)
                {
                    continue;
                }

                if (i != 0U)
                {
                    forward(i - 1U, source.port != cplat_hton16(sender_port()), buffer, received);
                    continue;
                }

                for (size_t receiver = 0U; receiver < kMaxReceivers; receiver++)
                {
                    forward(receiver, false, buffer, received);
                }
            }
        }
    }

    std::vector<uint16_t> ports_;
    filter pass_;
    std::thread worker_;
    cplat_socket sockets_[1U + kMaxReceivers] = {CPLAT_INVALID_SOCKET, CPLAT_INVALID_SOCKET, CPLAT_INVALID_SOCKET,
                                                 CPLAT_INVALID_SOCKET, CPLAT_INVALID_SOCKET};
    std::atomic<int64_t> stopping_{0};
};

/** 鍵を替える契機です。 */
enum class renewal_trigger
{
    request, /**< potr_service_renew_group_key() の呼び出し。 */
    period   /**< 周期の到来。 */
};

void PrintTo(renewal_trigger, std::ostream *);
void PrintTo(renewal_trigger value, std::ostream *output)
{
    *output << (value == renewal_trigger::request ? "request" : "period");
}

} // namespace

/** 1 台の送信役と複数の受信役を、証明書方式の一対多の通信種別で開く土台です。種別を指定しない場合は multicast です。 */
class certificateGroupKeyRenewTest : public testing::Test
{
  protected:
    void SetUp() override
    {
        std::vector<uint16_t> ports;

        {
            std::lock_guard<std::mutex> lock(s_mutex);

            for (receiver_log &log : s_logs)
            {
                log = receiver_log{};
            }

            s_traces.clear();
        }

        cplat_tracer *tracer = potr_tracer_get();
        cplat_tracer_stop(tracer);
        hook_ = cplat_tracer_set_hook(tracer, record_trace, nullptr);
        ASSERT_NE(nullptr, hook_);
        ASSERT_EQ(CPLAT_OK, cplat_tracer_set_stderr_level(tracer, CPLAT_TRACE_LEVEL_ERROR));
        ASSERT_EQ(CPLAT_OK, cplat_tracer_start(tracer));

        ASSERT_TRUE(allocateTestPorts(2U + 2U * kMaxReceivers, ports));
        relay_ = std::make_unique<multicast_relay>(ports);
        ASSERT_TRUE(relay_->start([this](size_t receiver, bool is_to_sender, uint32_t flags, uint8_t key_number)
                                  { return pass(receiver, is_to_sender, flags, key_number); }));

        global_ = global_configuration();
        global_.window_size = 128U;
        global_.udp_health_interval = porter_test_time_setting_ms(100U);
        global_.udp_health_timeout = porter_test_time_setting_ms(static_cast<uint64_t>(kHealthTimeoutMs));
        sender_ = std::make_unique<certificate_configuration>(POTR_TYPE_MULTICAST, 0, "server", "client",
                                                              relay_->group_port(), relay_->sender_port());
        sender_->definition.max_peers = static_cast<uint32_t>(kMaxReceivers);
    }

    void TearDown() override
    {
        stop_sending();
        (void)close_sender();

        for (potr_context *&receiver : receivers_)
        {
            if (receiver != nullptr)
            {
                (void)potr_service_close(receiver);
                receiver = nullptr;
            }
        }

        relay_.reset();
        cplat_tracer_stop(potr_tracer_get());
        cplat_tracer_remove_hook(potr_tracer_get(), hook_);
    }

    /** 以後に開くサービスの通信種別を決めます。送信役を開く前に呼びます。 */
    void use_type(potr_type type)
    {
        type_ = type;
        sender_->definition.type = type;

        if (type == POTR_TYPE_BROADCAST)
        {
            cplat_strcpy(sender_->definition.broadcast_addr, sizeof(sender_->definition.broadcast_addr),
                         "127.255.255.255");
        }
    }

    std::filesystem::path data_directory() const
    {
        return std::filesystem::path(sender_->certificate).parent_path();
    }

    int open_sender()
    {
        return potr_service_open(&global_, &sender_->definition, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                 nullptr, &sending_, nullptr);
    }

    int close_sender()
    {
        const int ret = (sending_ != nullptr) ? potr_service_close(sending_) : POTR_OK;

        sending_ = nullptr;

        return ret;
    }

    int open_receiver(size_t index, const char *identity)
    {
        configurations_[index] = std::make_unique<certificate_configuration>(
            type_, 0, identity, "server", relay_->receiver_port(index), relay_->relay_port(index));
        return potr_service_open(&global_, &configurations_[index]->definition, POTR_ROLE_RECEIVER, 0U, nullptr, 0U,
                                 nullptr, 0U, kRecorders[index], &receivers_[index], nullptr);
    }

    int close_receiver(size_t index)
    {
        const int ret = potr_service_close(receivers_[index]);

        receivers_[index] = nullptr;

        return ret;
    }

    /** 送信役が、いま DATA の保護に使う鍵の番号を返します。 */
    unsigned current_key()
    {
        potr_context *context = nullptr;
        unsigned number = 0U;

        if (potr_internal_handle_acquire(sending_, &context) == POTR_OK)
        {
            (void)cplat_local_lock_lock(context->certificate_mutex, cplat_timespan_infinity());
            number = context->group_keys.current.number;
            cplat_local_lock_unlock(context->certificate_mutex);
            potr_internal_handle_release(context);
        }

        return number;
    }

    bool is_distributing()
    {
        potr_context *context = nullptr;
        bool distributing = false;

        if (potr_internal_handle_acquire(sending_, &context) == POTR_OK)
        {
            (void)cplat_local_lock_lock(context->certificate_mutex, cplat_timespan_infinity());
            distributing = context->group_key_renewal.distributing != 0;
            cplat_local_lock_unlock(context->certificate_mutex);
            potr_internal_handle_release(context);
        }

        return distributing;
    }

    /** 送信役が、鍵の返信を待っている受信役の数を返します。 */
    size_t waiting_receiver_count()
    {
        potr_context *context = nullptr;
        size_t count = 0U;

        if (potr_internal_handle_acquire(sending_, &context) == POTR_OK)
        {
            (void)cplat_local_lock_lock(context->certificate_mutex, cplat_timespan_infinity());

            for (const potr_internal_receiver *each = context->receivers; each != nullptr; each = each->next)
            {
                count += (each->certificate.key_number_waiting != POTR_INTERNAL_GROUP_KEY_NUMBER_NONE) ? 1U : 0U;
            }

            cplat_local_lock_unlock(context->certificate_mutex);
            potr_internal_handle_release(context);
        }

        return count;
    }

    /** 指定した受信役に届くまで、text を繰り返して送ります。 */
    bool send_until_received(size_t receiver, const std::string &text, int64_t timeout_ms = 10000,
                             size_t *accepted = nullptr)
    {
        return wait_for(
            [&]
            {
                const int result = potr_service_send(sending_, POTR_PEER_NA, text.data(), text.size(), 0, nullptr);
                if (result == POTR_OK && accepted != nullptr)
                {
                    ++*accepted;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                const std::vector<std::string> data = snapshot(receiver).data;
                return !data.empty() && data.back() == text;
            },
            timeout_ms);
    }

    /** 5 ミリ秒ごとに、通し番号を付けたメッセージを送り始めます。 */
    void start_sending()
    {
        is_sending_.store(1);
        worker_ = std::thread(
            [this]
            {
                while (is_sending_.load() != 0)
                {
                    const std::string text = "m" + std::to_string(sent_count_.load());

                    if (potr_service_send(sending_, POTR_PEER_NA, text.data(), text.size(), POTR_SEND_BLOCKING,
                                          nullptr) == POTR_OK)
                    {
                        sent_count_.fetch_add(1U);
                    }
                    else
                    {
                        send_failures_.fetch_add(1U);
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
            });
    }

    /** start_sending() と同じ形のメッセージを 1 個送ります。 */
    int send_message()
    {
        const std::string text = "m" + std::to_string(sent_count_.load());
        const int ret =
            potr_service_send(sending_, POTR_PEER_NA, text.data(), text.size(), POTR_SEND_BLOCKING, nullptr);

        sent_count_.fetch_add((ret == POTR_OK) ? 1U : 0U);

        return ret;
    }

    /** 指定した受信役へのデータグラムだけを失わせて、メッセージを 1 個送ります。失わせた後に戻ります。 */
    bool send_message_losing_data(size_t receiver)
    {
        data_losses_[receiver].store(1U);
        return send_message() == POTR_OK && wait_for([&] { return data_losses_[receiver].load() == 0U; });
    }

    void stop_sending()
    {
        is_sending_.store(0);

        if (worker_.joinable())
        {
            worker_.join();
        }
    }

    /** start_sending() で送った番号のうち、first 以降のメッセージを、送った順に返します。 */
    std::vector<std::string> sent_messages(size_t first = 0U) const
    {
        std::vector<std::string> messages;

        for (size_t i = first; i < sent_count_.load(); i++)
        {
            messages.push_back("m" + std::to_string(i));
        }

        return messages;
    }

    /** 受信役に通知されたデータから、start_sending() で送ったメッセージだけを、通知された順に返します。 */
    static std::vector<std::string> received_messages(size_t receiver)
    {
        std::vector<std::string> messages;

        for (const std::string &text : snapshot(receiver).data)
        {
            if (text[0] == 'm')
            {
                messages.push_back(text);
            }
        }

        return messages;
    }

    /** 最後に送ったメッセージが届くまで待ちます。 */
    bool wait_for_last_message(size_t receiver)
    {
        const std::string last = "m" + std::to_string(sent_count_.load() - 1U);

        return wait_for(
            [&]
            {
                const std::vector<std::string> messages = received_messages(receiver);
                return !messages.empty() && messages.back() == last;
            });
    }

    /** 契機に応じて、鍵を替えることを求めます。周期の場合は、周期の到来を待つだけです。 */
    int trigger(renewal_trigger kind)
    {
        return (kind == renewal_trigger::request) ? potr_service_renew_group_key(sending_) : POTR_OK;
    }

    /** 捨てる残りの数があれば 1 減らし、捨てるかどうかを返します。テストが同時に 0 へ戻しても、0 を下回りません。 */
    static bool take_loss(std::atomic<unsigned> &losses)
    {
        unsigned rest = losses.load();

        while (rest != 0U && !losses.compare_exchange_weak(rest, rest - 1U))
        {
        }

        return rest != 0U;
    }

    /** データグラムを渡すかどうかを決めます。中継のスレッドから呼びます。 */
    bool pass(size_t receiver, bool is_to_sender, uint32_t flags, uint8_t key_number)
    {
        if (!is_to_sender)
        {
            forwarded_[receiver].fetch_add(1U);
        }

        if ((flags & POTR_FLAG_HANDSHAKE) != 0U && is_to_sender)
        {
            handshakes_[receiver].fetch_add(1U);
        }

        if (!is_to_sender && (flags & POTR_FLAG_DATA) != 0U && key_number > highest_data_key_.load())
        {
            highest_data_key_.store(key_number);
            acknowledged_at_switch_.store(acknowledged_.load());
        }

        if (is_to_sender && is_return_cut_[receiver].load() != 0U)
        {
            return false;
        }

        if (!is_to_sender && (flags & POTR_FLAG_DATA) != 0U && take_loss(data_losses_[receiver]))
        {
            return false;
        }

        if (is_armed_.load() == 0)
        {
            return true;
        }

        std::atomic<unsigned> *losses = nullptr;

        if ((flags & POTR_FLAG_KEY) != 0U)
        {
            losses = &key_losses_[receiver];
        }
        else if ((flags & POTR_FLAG_KEY_ACK) != 0U)
        {
            losses = &acknowledgement_losses_[receiver];
        }
        else
        {
            return true;
        }

        if (take_loss(*losses))
        {
            lost_.fetch_add(1U);
            return false;
        }

        if ((flags & POTR_FLAG_KEY_ACK) != 0U)
        {
            acknowledged_.fetch_or(1U << receiver);
        }

        return true;
    }

    testing::NiceMock<Mock_openssl> mock_openssl_;
    potr_global_config global_ = {};
    std::unique_ptr<multicast_relay> relay_;
    std::unique_ptr<certificate_configuration> sender_;
    std::unique_ptr<certificate_configuration> configurations_[kMaxReceivers];
    potr_type type_ = POTR_TYPE_MULTICAST;
    int _pad_type_ = 0;
    potr_context *sending_ = nullptr;
    potr_context *receivers_[kMaxReceivers] = {};
    cplat_tracer_hook_entry *hook_ = nullptr;
    std::thread worker_;
    std::atomic<size_t> sent_count_{0U};
    std::atomic<size_t> send_failures_{0U};
    std::atomic<unsigned> is_sending_{0U};
    std::atomic<unsigned> is_armed_{0U};                               /**< KEY と KEY_ACK の観測を始めたか。 */
    std::atomic<unsigned> key_losses_[kMaxReceivers] = {};             /**< 受信役ごとの、以後に捨てる KEY の数。 */
    std::atomic<unsigned> acknowledgement_losses_[kMaxReceivers] = {}; /**< 受信役ごとの、以後に捨てる KEY_ACK の数。 */
    std::atomic<unsigned> data_losses_[kMaxReceivers] = {};            /**< 受信役ごとの、以後に捨てる DATA の数。 */
    std::atomic<unsigned> is_return_cut_[kMaxReceivers] = {}; /**< 受信役から送信役へのパケットをすべて捨てるか。 */
    std::atomic<unsigned> forwarded_[kMaxReceivers] = {};     /**< 受信役へ中継したパケットの数。 */
    std::atomic<unsigned> handshakes_[kMaxReceivers] = {};    /**< 受信役が送ったハンドシェイクのパケットの数。 */
    std::atomic<unsigned> lost_{0U};                          /**< 捨てた KEY と KEY_ACK の数。 */
    std::atomic<unsigned> acknowledged_{0U};                  /**< KEY_ACK を送信役へ渡した受信役のビットの組。 */
    std::atomic<unsigned> acknowledged_at_switch_{0U}; /**< 最大の鍵の番号の DATA を初めて見た時点の acknowledged_。 */
    std::atomic<unsigned> highest_data_key_{0U};       /**< DATA に載った最大の鍵の番号。 */
};

/** porter が読む単調時計を、テストが進める土台です。監視の期限を 30 秒とします。 */
class certificateGroupKeyRenewClockTest : public certificateGroupKeyRenewTest
{
  protected:
    void SetUp() override
    {
        clock_.install(mock_cplat_);
        clock_.install_waits(mock_cplat_);
        certificateGroupKeyRenewTest::SetUp();
        global_.udp_health_timeout = porter_test_time_setting_ms(static_cast<uint64_t>(kSteppedTimeoutMs));
    }

    /**
     * 時計を進め、開いている受信役のすべてに、進めた後のパケットが届くまで待ちます。
     * 監視の期限は、パケットが届くたびに延びるため、進める幅の合計が監視の期限を超えても切れません。
     */
    bool advance(int64_t milliseconds)
    {
        unsigned before[kMaxReceivers] = {};

        clock_.advance(milliseconds);

        for (size_t i = 0U; i < kMaxReceivers; i++)
        {
            before[i] = forwarded_[i].load();
        }

        return wait_for(
            [&]
            {
                for (size_t i = 0U; i < kMaxReceivers; i++)
                {
                    if (receivers_[i] != nullptr && forwarded_[i].load() < before[i] + 2U)
                    {
                        return false;
                    }
                }
                return true;
            });
    }

    /** 条件が成り立つまで、時計を 5 秒ずつ進めます。進める幅の合計は、limit_ms までです。 */
    bool advance_until(const std::function<bool()> &condition, int64_t limit_ms)
    {
        for (int64_t advanced = 0; advanced < limit_ms; advanced += kStepMs)
        {
            if (wait_for(condition, 50))
            {
                return true;
            }

            if (!advance(kStepMs))
            {
                return false;
            }
        }

        return wait_for(condition);
    }

    /**
     * 送信役の鍵の番号が 2 になるまで待ちます。losses は、失わせる KEY と KEY_ACK の数の合計です。
     * 時計を 5 秒ずつ進めるのは、鍵を配り始めるまでです。配り始めた後は、KEY か KEY_ACK が失われるたびに、
     * KEY を送り直す間隔だけ進めます。返信が遅れても、鍵を配る期限 (30 秒) を過ぎて切り替わることはありません。
     */
    bool wait_for_switch(unsigned losses)
    {
        if (!advance_until([&] { return is_distributing() || current_key() == 2U; }, kSteppedPeriodMs + kStepMs))
        {
            return false;
        }

        for (unsigned i = 1U; i <= losses; i++)
        {
            if (!wait_for([&] { return lost_.load() >= i; }) || !advance(kKeyResendMs))
            {
                return false;
            }
        }

        return wait_for([&] { return current_key() == 2U; });
    }

    porter_test_clock clock_;
    testing::NiceMock<Mock_cplat> mock_cplat_;
};

namespace
{

/** 鍵を替える契機と、1 台の受信役について失わせるパケットの組です。 */
struct loss_case
{
    const char *name;
    renewal_trigger trigger;
    unsigned key_losses;             /**< 失わせる KEY の数。 */
    unsigned acknowledgement_losses; /**< 失わせる KEY_ACK の数。 */
    int _pad;
};

void PrintTo(const loss_case &, std::ostream *);
void PrintTo(const loss_case &value, std::ostream *output)
{
    *output << value.name;
}

} // namespace

class certificateGroupKeyRenewLossTest : public certificateGroupKeyRenewClockTest,
                                         public testing::WithParamInterface<loss_case>
{
};

// 鍵を替える間も送信が止まらず、全員の返信がそろった時点で切り替わることの確認 (AC-03)
// potr-req: id=POTR-SECURITY-FUNC-017; uuid=51aa870b-c12e-43ab-967f-038b0c618785
// potr-req: id=POTR-SECURITY-FUNC-020; uuid=4d4c5eac-4047-4837-a347-5b8a7d9b7e27
TEST_P(certificateGroupKeyRenewLossTest, data_continues_while_key_is_replaced)
{
    // Arrange
    const loss_case &param = GetParam();
    if (param.trigger == renewal_trigger::period)
    {
        // [状態] - 周期で替える場合は、送信役の group_key_renew_interval を 60 秒とする。
        sender_->definition.group_key_renew_interval =
            porter_test_time_setting_ms(static_cast<uint64_t>(kSteppedPeriodMs));
    }

    // [状態] - 送信役 1 台と受信役 3 台を開く。
    // [状態確認] - open_sender() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, open_sender());

    for (size_t i = 0U; i < 3U; i++)
    {
        ASSERT_EQ(POTR_OK, open_receiver(i, "client")); // [状態確認] - open_receiver() の戻り値が POTR_OK であること。
        ASSERT_TRUE(send_until_received(i, "ready"));   // [状態確認] - 受信役に "ready" が届くこと。
    }

    // [状態] - 受信役 1 について、param の数だけ KEY と KEY_ACK を失わせる。
    key_losses_[1].store(param.key_losses);
    acknowledgement_losses_[1].store(param.acknowledgement_losses);
    ASSERT_EQ(1U, current_key()); // [状態確認] - 送信役のいまの鍵の番号が 1 であること。
    is_armed_.store(1U);
    start_sending();

    // Pre-Assert

    // Act
    const int trigger_ret = trigger(param.trigger); // [手順] - 送信を続けながら、param の契機で鍵を替える。

    // [手順] - 周期の到来と KEY の送り直しの時刻が来るように、時計を進めながら、切り替えを待つ。
    const bool switched = wait_for_switch(param.key_losses + param.acknowledgement_losses);
    std::this_thread::sleep_for(std::chrono::milliseconds(300)); // [手順] - 替えた後も 300 ミリ秒の間、送信を続ける。
    stop_sending();
    bool arrived = true;

    for (size_t i = 0U; i < 3U; i++)
    {
        arrived = wait_for_last_message(i) && arrived;
    }

    // Assert
    EXPECT_EQ(POTR_OK, trigger_ret);      // [確認_正常系 回数=PARAM] - trigger_ret が POTR_OK であること。
    EXPECT_TRUE(switched);                // [確認_正常系 回数=PARAM] - 送信役の鍵の番号が 2 になること。
    EXPECT_TRUE(arrived);                 // [確認_正常系 回数=PARAM] - 全員に最後のメッセージが届くこと。
    EXPECT_EQ(0U, send_failures_.load()); // [確認_正常系 回数=PARAM] - 失敗した送信がないこと。

    // [確認_正常系 回数=PARAM] - 捨てた KEY と KEY_ACK の数が、param の数と一致すること。
    EXPECT_EQ(param.key_losses + param.acknowledgement_losses, lost_.load());

    // [確認_正常系 回数=PARAM] - 番号 2 の DATA を初めて送った時点で、3 台の返信がそろっていること。
    EXPECT_EQ(7U, acknowledged_at_switch_.load());

    for (size_t i = 0U; i < 3U; i++)
    {
        // [確認_正常系 回数=PARAM*3] - 受信役に届いたメッセージが、送った順と一致すること。(欠落と重複がないことの確認)
        EXPECT_EQ(sent_messages(), received_messages(i));

        // [確認_正常系 回数=PARAM*3] - 切断の通知がないこと。
        EXPECT_EQ(0U, snapshot(i).disconnected);
    }
}

INSTANTIATE_TEST_SUITE_P(losses, certificateGroupKeyRenewLossTest,
                         testing::Values(loss_case{"request", renewal_trigger::request, 0U, 0U, 0},
                                         loss_case{"period", renewal_trigger::period, 0U, 0U, 0},
                                         loss_case{"request_key_lost", renewal_trigger::request, 2U, 0U, 0},
                                         loss_case{"request_key_ack_lost", renewal_trigger::request, 0U, 2U, 0}),
                         [](const testing::TestParamInfo<loss_case> &param_info)
                         { return std::string(param_info.param.name); });

class certificateGroupKeyRenewRevocationTest : public certificateGroupKeyRenewClockTest,
                                               public testing::WithParamInterface<renewal_trigger>
{
};

// 失効した受信役だけが、鍵を替えた後の DATA を受け取れないことの確認 (AC-04)
// potr-req: id=POTR-SECURITY-FUNC-018; uuid=937cf768-6c4e-492d-b8a5-535bda01bdb4
TEST_P(certificateGroupKeyRenewRevocationTest, revoked_receiver_is_excluded)
{
    // Arrange
    // [状態] - 送信役に、どの受信役も登録していない失効リストを設定する。
    revocation_file revocations(data_directory(), "crl.pem");
    sender_->definition.crl_file = revocations.c_str();

    if (GetParam() == renewal_trigger::period)
    {
        // [状態] - 周期で替える場合は、送信役の group_key_renew_interval を 60 秒とする。
        sender_->definition.group_key_renew_interval =
            porter_test_time_setting_ms(static_cast<uint64_t>(kSteppedPeriodMs));
    }

    ASSERT_EQ(POTR_OK, open_sender()); // [状態確認] - open_sender() の戻り値が POTR_OK であること。

    // [状態] - 受信役 0 は client.pem、受信役 1 と 2 は server.pem で開く。
    for (size_t i = 0U; i < 3U; i++)
    {
        // [状態確認] - open_receiver() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, open_receiver(i, (i == 0U) ? "client" : "server"));
        ASSERT_TRUE(send_until_received(i, "ready")); // [状態確認] - 受信役に "ready" が届くこと。
    }

    // [状態] - 失効リストのファイルを、client.pem を登録したものに置き換える。
    revocations.replace("client_revoked_crl.pem");
    ASSERT_EQ(1U, current_key()); // [状態確認] - 送信役のいまの鍵の番号が 1 であること。
    start_sending();

    // Pre-Assert

    // Act
    const int trigger_ret = trigger(GetParam()); // [手順] - 送信を続けながら、param の契機で鍵を替える。

    // [手順] - 周期が来るように、時計を進めながら、切り替えを待つ。
    const bool switched = wait_for_switch(0U);
    const size_t sent_at_switch = sent_count_.load() + 1U; /* 送信の途中にあり得る 1 個を含む。 */

    // [手順] - 受信役 0 が切断を通知するまで、時計を 5 秒ずつ進めながら待機する。
    const bool disconnected =
        advance_until([&] { return snapshot(0U).disconnected == 1U; }, kSteppedTimeoutMs + kStepMs);
    const unsigned handshakes_before = handshakes_[0].load();

    // [手順] - 受信役 0 が鍵の確立をやり直すまで待ち、その後も 1 秒の間、かつ切り替えの後に 20 個を送るまで、送信を続ける。
    const bool retried = wait_for([&] { return handshakes_[0].load() > handshakes_before; });
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    (void)wait_for([&] { return sent_count_.load() >= sent_at_switch + 20U; });
    stop_sending();
    const bool arrived = wait_for_last_message(1U) && wait_for_last_message(2U);
    const size_t received_at_end = received_messages(0U).size();

    // Assert
    EXPECT_EQ(POTR_OK, trigger_ret);      // [確認_正常系 回数=PARAM] - trigger_ret が POTR_OK であること。
    EXPECT_TRUE(switched);                // [確認_正常系 回数=PARAM] - 送信役の鍵の番号が 2 になること。
    EXPECT_TRUE(arrived);                 // [確認_正常系 回数=PARAM] - 受信役 1 と 2 に最後のメッセージが届くこと。
    EXPECT_EQ(0U, send_failures_.load()); // [確認_正常系 回数=PARAM] - 失敗した送信がないこと。
    EXPECT_TRUE(disconnected);            // [確認_異常系 回数=PARAM] - 失効した受信役 0 が切断を通知すること。

    // [確認_異常系 回数=PARAM] - 失効した受信役 0 に届いたメッセージが、鍵を替えるまでに送った数を超えないこと。
    EXPECT_GE(sent_at_switch, received_at_end);

    // [確認_正常系 回数=PARAM] - 鍵を替えた後に、メッセージを 20 個以上送ったこと。
    EXPECT_LE(sent_at_switch + 20U, sent_count_.load());

    // [確認_異常系 回数=PARAM] - 失効した受信役 0 が、切断の後に鍵の確立をやり直していること。(拒まれていることの確認)
    EXPECT_TRUE(retried);
    EXPECT_EQ(1U, snapshot(0U).connected); // [確認_異常系 回数=PARAM] - 失効した受信役 0 が再び接続しないこと。

    for (size_t i = 1U; i < 3U; i++)
    {
        // [確認_正常系 回数=PARAM*2] - 失効していない受信役に届いたメッセージが、送った順と一致すること。
        EXPECT_EQ(sent_messages(), received_messages(i));

        // [確認_正常系 回数=PARAM*2] - 失効していない受信役に、切断の通知がないこと。
        EXPECT_EQ(0U, snapshot(i).disconnected);
    }
}

INSTANTIATE_TEST_SUITE_P(triggers, certificateGroupKeyRenewRevocationTest,
                         testing::Values(renewal_trigger::request, renewal_trigger::period),
                         [](const testing::TestParamInfo<renewal_trigger> &param_info)
                         { return testing::PrintToString(param_info.param); });

// 送出上限に達する速さで送っている間に受信役が失効しても、残りの受信役への送信が止まらないことの確認 (AC-04)
// potr-req: id=POTR-SECURITY-FUNC-017; uuid=51aa870b-c12e-43ab-967f-038b0c618785
TEST_F(certificateGroupKeyRenewTest, sending_at_full_speed_does_not_stop_when_receiver_is_revoked)
{
    // Arrange
    // [状態] - 遅い受信役の除外を無効にし、送出上限の期限を 30 秒とする。外した受信役の送出上限が残ると、送信がその期限まで止まる。
    global_.flow_control_excluded_receiver_count = POTR_FLOW_CONTROL_DISABLED;
    global_.flow_control_excluded_receiver_percent = POTR_FLOW_CONTROL_DISABLED;
    global_.flow_control_request_lifetime = porter_test_time_setting_ms(30000U);
    global_.udp_health_timeout = porter_test_time_setting_ms(10000U);
    global_.window_size = 32U;

    // [状態] - 送信役に、どの受信役も登録していない失効リストを設定する。
    revocation_file revocations(data_directory(), "crl.pem");
    sender_->definition.crl_file = revocations.c_str();
    ASSERT_EQ(POTR_OK, open_sender()); // [状態確認] - open_sender() の戻り値が POTR_OK であること。

    // [状態] - 受信役 0 は client.pem、受信役 1 は server.pem で開く。
    for (size_t i = 0U; i < 2U; i++)
    {
        // [状態確認] - open_receiver() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, open_receiver(i, (i == 0U) ? "client" : "server"));
        ASSERT_TRUE(send_until_received(i, "ready")); // [状態確認] - 受信役に "ready" が届くこと。
    }

    // [状態] - 失効リストのファイルを、client.pem を登録したものに置き換える。
    revocations.replace("client_revoked_crl.pem");
    const std::string text(200U, 'x');
    int send_ret = POTR_OK;
    int renew_ret = POTR_ERR_UNKNOWN;
    std::chrono::steady_clock::duration longest{0};
    const auto started = std::chrono::steady_clock::now();
    auto switched = started; /* 鍵の番号が 2 になったことを確かめた時刻。 */
    size_t sent_before = 0U; /* 鍵の交換を求める前に送った数。 */
    size_t sent_after = 0U;  /* 鍵の番号が 2 になった後に送った数。 */
    bool is_requested = false;
    bool is_switched = false;

    // Pre-Assert

    // Act
    // [手順] - 間をおかずに送り続け、1 秒が過ぎ、かつ 100 個を送った時点で potr_service_renew_group_key() を呼び出す。
    // [手順] - 鍵の番号が 2 になった後も、2 秒が過ぎ、かつ 100 個を送るまで続ける。全体では最長 20 秒とする。
    while (send_ret == POTR_OK && std::chrono::steady_clock::now() - started < std::chrono::seconds(20) &&
           (sent_after < 100U || std::chrono::steady_clock::now() - switched < std::chrono::seconds(2)))
    {
        if (!is_requested && sent_before >= 100U &&
            std::chrono::steady_clock::now() - started >= std::chrono::seconds(1))
        {
            is_requested = true;
            renew_ret = potr_service_renew_group_key(sending_);
        }

        if (is_requested && !is_switched && current_key() == 2U)
        {
            is_switched = true;
            switched = std::chrono::steady_clock::now();
        }

        const auto before = std::chrono::steady_clock::now();
        send_ret = potr_service_send(sending_, POTR_PEER_NA, text.data(), text.size(), POTR_SEND_BLOCKING, nullptr);
        const auto elapsed = std::chrono::steady_clock::now() - before;
        if (elapsed > longest)
        {
            longest = elapsed;
        }

        sent_before += is_requested ? 0U : 1U;
        sent_after += is_switched ? 1U : 0U;
    }

    const unsigned key = current_key();

    // Assert
    EXPECT_EQ(POTR_OK, send_ret);  // [確認_正常系] - 送信がすべて成功すること。
    EXPECT_EQ(POTR_OK, renew_ret); // [確認_正常系] - renew_ret が POTR_OK であること。
    EXPECT_EQ(2U, key);            // [確認_正常系] - 送信役の鍵の番号が 2 になること。
    EXPECT_LE(100U, sent_after);   // [確認_正常系] - 鍵を替えた後に、メッセージを 100 個以上送ったこと。

    // [確認_正常系] - 1 回の送信にかかった時間の最長が、10 秒より短いこと。
    EXPECT_GT(10000, std::chrono::duration_cast<std::chrono::milliseconds>(longest).count());
}

namespace
{

/** 受信役 1 の返信が届かない原因です。 */
struct silence_case
{
    const char *name;
    int loses_key; /**< KEY も失わせるなら 1、KEY_ACK だけを失わせるなら 0。 */
    int _pad;
};

void PrintTo(const silence_case &, std::ostream *);
void PrintTo(const silence_case &value, std::ostream *output)
{
    *output << value.name;
}

constexpr unsigned kLoseAll = 1000000U;

} // namespace

class certificateGroupKeyRenewDeadlineTest : public certificateGroupKeyRenewClockTest,
                                             public testing::WithParamInterface<silence_case>
{
};

// 返信のない受信役がいても期限で切り替わり、KEY も届かなかった受信役は鍵の確立をやり直して、KEY_ACK だけが届かなかった受信役は切断せずに、復帰することの確認 (AC-05)
// potr-req: id=POTR-SECURITY-FUNC-020; uuid=4d4c5eac-4047-4837-a347-5b8a7d9b7e27
TEST_P(certificateGroupKeyRenewDeadlineTest, silent_receiver_returns_after_deadline)
{
    // Arrange
    ASSERT_EQ(POTR_OK, open_sender()); // [状態確認] - open_sender() の戻り値が POTR_OK であること。

    for (size_t i = 0U; i < 3U; i++)
    {
        ASSERT_EQ(POTR_OK, open_receiver(i, "client")); // [状態確認] - open_receiver() の戻り値が POTR_OK であること。
        ASSERT_TRUE(send_until_received(i, "ready"));   // [状態確認] - 受信役に "ready" が届くこと。
    }

    // [状態] - 受信役 1 の KEY_ACK をすべて失わせる。param に応じて、KEY もすべて失わせる。
    acknowledgement_losses_[1].store(kLoseAll);
    key_losses_[1].store((GetParam().loses_key != 0) ? kLoseAll : 0U);
    is_armed_.store(1U);
    const unsigned handshakes_before = handshakes_[1].load();
    start_sending();

    // Pre-Assert

    // Act
    // [手順] - 送信を続けながら、potr_service_renew_group_key(sending_) を呼び出し、鍵を配り始めるまで待つ。
    const int renew_ret = potr_service_renew_group_key(sending_);
    const bool distributing = wait_for([&] { return is_distributing(); });

    // [手順] - 期限の 30 秒より前の 20 秒だけ時計を進め、300 ミリ秒の間、切り替わらないことを確かめる。
    const bool is_alive = advance(kBeforeDeadlineMs);
    const bool is_early = wait_for([&] { return current_key() == 2U; }, 300);

    // [手順] - 期限の後まで時計をさらに 15 秒進め、切り替えを待つ。
    clock_.advance(kPastDeadlineMs);
    const bool switched = wait_for([&] { return current_key() == 2U; });

    if (GetParam().loses_key != 0)
    {
        // [手順] - KEY も失わせた場合は、受信役 1 が鍵の確立をやり直すまで損失を続ける。(送り直した KEY が先に届くと、やり直す前に返信するため)
        (void)advance_until([&] { return handshakes_[1].load() > handshakes_before; }, kSteppedTimeoutMs + kStepMs);
    }

    acknowledgement_losses_[1].store(0U); // [手順] - 受信役 1 の KEY と KEY_ACK を戻す。
    key_losses_[1].store(0U);

    // [手順] - 受信役 1 の KEY_ACK が送信役へ届くまで待機する。
    const bool returned = advance_until([&] { return (acknowledged_.load() & 2U) != 0U; }, kSteppedTimeoutMs + kStepMs);
    const bool has_retried = handshakes_[1].load() > handshakes_before;

    // [手順] - 復帰した後に送ったメッセージが受信役 1 に届くまで待ち、さらに 20 個を送るまで送信を続ける。
    const size_t sent_at_return = sent_count_.load() + 1U;
    const bool resumed = wait_for(
        [&]
        {
            const std::vector<std::string> messages = received_messages(1U);
            return !messages.empty() && std::stoul(messages.back().substr(1U)) >= sent_at_return;
        });
    const size_t first_after_return = sent_count_.load() + 1U;
    (void)wait_for([&] { return sent_count_.load() >= first_after_return + 20U; });
    stop_sending();
    const bool arrived = wait_for_last_message(0U) && wait_for_last_message(1U) && wait_for_last_message(2U);
    std::vector<std::string> tail = received_messages(1U);
    const std::vector<std::string> expected_tail = sent_messages(first_after_return);

    if (tail.size() > expected_tail.size())
    {
        tail.erase(tail.begin(), tail.end() - static_cast<std::ptrdiff_t>(expected_tail.size()));
    }

    // Assert
    EXPECT_EQ(POTR_OK, renew_ret); // [確認_正常系 回数=PARAM] - renew_ret が POTR_OK であること。
    EXPECT_TRUE(switched);         // [確認_正常系 回数=PARAM] - 送信役の鍵の番号が 2 になること。

    EXPECT_TRUE(distributing); // [確認_正常系 回数=PARAM] - 送信役が次の鍵を配り始めること。
    EXPECT_TRUE(is_alive);     // [確認_正常系 回数=PARAM] - 時計を進めた後も、受信役にパケットが届くこと。
    EXPECT_FALSE(is_early);    // [確認_正常系 回数=PARAM] - 切り替えが、実効の health_timeout より早くないこと。
    EXPECT_TRUE(resumed);      // [確認_正常系 回数=PARAM] - 復帰した後のメッセージが受信役 1 に届くこと。
    EXPECT_TRUE(returned);     // [確認_正常系 回数=PARAM] - 受信役 1 の KEY_ACK が送信役へ届くこと。

    // [確認_正常系 回数=PARAM] - 受信役 1 が鍵の確立をやり直すのが、KEY も失わせた場合だけであること。
    EXPECT_EQ(GetParam().loses_key != 0, has_retried);

    // [確認_正常系 回数=PARAM] - 受信役 1 に切断の通知があるのが、KEY も失わせた場合だけであること。
    EXPECT_EQ((GetParam().loses_key != 0) ? 1U : 0U, snapshot(1U).disconnected);
    EXPECT_TRUE(arrived); // [確認_正常系 回数=PARAM] - 全員に最後のメッセージが届くこと。

    // [確認_正常系 回数=PARAM] - 復帰した後のメッセージが、受信役 1 に欠落なく届くこと。
    EXPECT_EQ(expected_tail, tail);
    EXPECT_FALSE(expected_tail.empty()); // [確認_正常系 回数=PARAM] - 復帰した後に送ったメッセージがあること。

    for (size_t i = 0U; i < 3U; i += 2U)
    {
        // [確認_正常系 回数=PARAM*2] - 返信した受信役に届いたメッセージが、送った順と一致すること。
        EXPECT_EQ(sent_messages(), received_messages(i));

        // [確認_正常系 回数=PARAM*2] - 返信した受信役に、切断の通知がないこと。
        EXPECT_EQ(0U, snapshot(i).disconnected);
    }
}

INSTANTIATE_TEST_SUITE_P(silences, certificateGroupKeyRenewDeadlineTest,
                         testing::Values(silence_case{"key_and_key_ack_lost", 1, 0},
                                         silence_case{"key_ack_lost", 0, 0}),
                         [](const testing::TestParamInfo<silence_case> &param_info)
                         { return std::string(param_info.param.name); });

// KEY_ACK が届かないまま次に鍵を替えると、その受信役を待たずに切り替わり、受信役が切断を検出し、鍵の確立をやり直して復帰することの確認 (AC-05)
// potr-req: id=POTR-SECURITY-FUNC-020; uuid=4d4c5eac-4047-4837-a347-5b8a7d9b7e27
TEST_F(certificateGroupKeyRenewClockTest, receiver_silent_until_next_renewal_is_released)
{
    // Arrange
    ASSERT_EQ(POTR_OK, open_sender()); // [状態確認] - open_sender() の戻り値が POTR_OK であること。

    for (size_t i = 0U; i < 2U; i++)
    {
        ASSERT_EQ(POTR_OK, open_receiver(i, "client")); // [状態確認] - open_receiver() の戻り値が POTR_OK であること。
        ASSERT_TRUE(send_until_received(i, "ready"));   // [状態確認] - 受信役に "ready" が届くこと。
    }

    // [状態] - 受信役 1 の KEY_ACK をすべて失わせ、期限で番号 2 の鍵に切り替わった状態にする。
    acknowledgement_losses_[1].store(kLoseAll);
    is_armed_.store(1U);
    const unsigned handshakes_before = handshakes_[1].load();

    // [状態確認] - potr_service_renew_group_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_renew_group_key(sending_));
    ASSERT_TRUE(wait_for([&] { return is_distributing(); })); // [状態確認] - 送信役が次の鍵を配っている状態になること。

    // [状態] - 切り替えの期限を過ぎるまで、時計を 2 回に分けて進める。
    // [状態確認] - 時計を進めた後も、受信役にパケットが届くこと。
    ASSERT_TRUE(advance(kBeforeDeadlineMs));
    ASSERT_TRUE(advance(kPastDeadlineMs));                      // [状態確認] - 同じく、パケットが届くこと。
    ASSERT_TRUE(wait_for([&] { return current_key() == 2U; })); // [状態確認] - 送信役の鍵の番号が 2 になること。

    // Pre-Assert

    // Act
    const unsigned handshakes_after_switch = handshakes_[1].load();
    const int renew_ret = potr_service_renew_group_key(sending_); // [手順] - もう一度、鍵を替えることを求める。

    // [手順] - 時計を進めずに、切り替えを最長 10 秒待つ。
    const bool switched = wait_for([&] { return current_key() == 3U; });

    // [手順] - 受信役 1 が切断を検出するまで、時計を 5 秒ずつ進めながら待ち、続けて "after" が届くまで送る。
    const bool disconnected =
        advance_until([&] { return snapshot(1U).disconnected == 1U; }, kSteppedTimeoutMs + kStepMs);
    const bool returned = send_until_received(1U, "after");

    // Assert
    // [確認_正常系] - 最初の切り替えの時点では、受信役 1 が鍵の確立をやり直していないこと。
    EXPECT_EQ(handshakes_before, handshakes_after_switch);
    EXPECT_EQ(POTR_OK, renew_ret); // [確認_正常系] - renew_ret が POTR_OK であること。

    // [確認_正常系] - 受信役 1 を待たず、実効の health_timeout (30 秒) より早く、送信役の鍵の番号が 3 になること。
    EXPECT_TRUE(switched);
    EXPECT_TRUE(disconnected); // [確認_異常系] - 受信役 1 に、切断の通知が 1 回あること。
    EXPECT_TRUE(returned);     // [確認_正常系] - 受信役 1 に "after" が届くこと。

    // [確認_正常系] - 受信役 1 が鍵の確立をやり直したこと。
    EXPECT_LT(handshakes_after_switch, handshakes_[1].load());
    EXPECT_EQ(0U, snapshot(0U).disconnected); // [確認_正常系] - 受信役 0 に、切断の通知がないこと。
}

class certificateGroupKeyRenewReturnPathTest : public certificateGroupKeyRenewClockTest,
                                               public testing::WithParamInterface<potr_type>
{
};

// 返信の経路が途切れたまま鍵が切り替わり、その前後に DATA が欠けても、再送を待つ期限の前に経路が戻ると、再送を受け、切断せずに受信を続けることの確認 (AC-05)
// potr-req: id=POTR-SECURITY-FUNC-020; uuid=4d4c5eac-4047-4837-a347-5b8a7d9b7e27
TEST_P(certificateGroupKeyRenewReturnPathTest, lost_data_is_resent_after_return_path_recovers)
{
    // Arrange
    use_type(GetParam());
    ASSERT_EQ(POTR_OK, open_sender()); // [状態確認] - open_sender() の戻り値が POTR_OK であること。

    for (size_t i = 0U; i < 2U; i++)
    {
        ASSERT_EQ(POTR_OK, open_receiver(i, "client")); // [状態確認] - open_receiver() の戻り値が POTR_OK であること。
        ASSERT_TRUE(send_until_received(i, "ready"));   // [状態確認] - 受信役に "ready" が届くこと。
    }

    // [状態] - 受信役 1 から送信役へのパケットを、すべて失わせる。
    is_return_cut_[1].store(1U);
    is_armed_.store(1U);
    const unsigned handshakes_before = handshakes_[1].load();

    // Pre-Assert

    // Act
    const int renew_ret = potr_service_renew_group_key(sending_); // [手順] - 鍵を替えることを求める。

    const bool distributing = wait_for([&] { return is_distributing(); });

    // [手順] - 切り替えの期限の 10 秒前まで時計を進める。(再送を待つ期限の内に、切り替えと経路の復帰を終えるため)
    const bool is_alive = advance(kBeforeDeadlineMs);

    // [手順] - 切り替えの前に、受信役 1 への DATA を 1 個失わせ、続けて 1 個送る。
    const bool lost_before = send_message_losing_data(1U);
    const int before_ret = send_message();
    const unsigned key_before = current_key();

    // [手順] - 切り替えの期限の後まで時計をさらに 15 秒進め、切り替えを待つ。欠けた DATA の再送を待つ期限は、15 秒より後に来る。
    clock_.advance(kPastDeadlineMs);
    const bool switched = wait_for([&] { return current_key() == 2U; });

    // [手順] - 切り替えの後にも、受信役 1 への DATA を 1 個失わせ、続けて 1 個送る。
    const bool lost_after = send_message_losing_data(1U);
    const int after_ret = send_message();
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    const std::vector<std::string> received_while_cut = received_messages(1U);
    is_return_cut_[1].store(0U); // [手順] - 受信役 1 から送信役への経路を戻す。
    const bool recovered = wait_for_last_message(1U);
    const int last_ret = send_message(); // [手順] - 復帰した後に、もう 1 個送る。
    const bool arrived = wait_for_last_message(0U) && wait_for_last_message(1U);

    // Assert
    EXPECT_EQ(POTR_OK, renew_ret);  // [確認_正常系 回数=PARAM] - renew_ret が POTR_OK であること。
    EXPECT_TRUE(distributing);      // [確認_正常系 回数=PARAM] - 送信役が次の鍵を配り始めること。
    EXPECT_TRUE(is_alive);          // [確認_正常系 回数=PARAM] - 時計を進めた後も、受信役にパケットが届くこと。
    EXPECT_EQ(1U, key_before);      // [確認_正常系 回数=PARAM] - 最初の DATA を送った時点の鍵の番号が 1 であること。
    EXPECT_TRUE(switched);          // [確認_正常系 回数=PARAM] - 送信役の鍵の番号が 2 になること。
    EXPECT_TRUE(lost_before);       // [確認_異常系 回数=PARAM] - 切り替えの前の DATA が 1 個失われること。
    EXPECT_TRUE(lost_after);        // [確認_異常系 回数=PARAM] - 切り替えの後の DATA が 1 個失われること。
    EXPECT_EQ(POTR_OK, before_ret); // [確認_正常系 回数=PARAM] - before_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, after_ret);  // [確認_正常系 回数=PARAM] - after_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, last_ret);   // [確認_正常系 回数=PARAM] - last_ret が POTR_OK であること。

    // [確認_異常系 回数=PARAM] - 経路が途切れている間は、欠けた DATA より後が受信役 1 に渡らないこと。
    EXPECT_TRUE(received_while_cut.empty());
    EXPECT_TRUE(recovered); // [確認_正常系 回数=PARAM] - 経路が戻ると、途切れている間の最後のメッセージが届くこと。
    EXPECT_TRUE(arrived);   // [確認_正常系 回数=PARAM] - 復帰した後のメッセージが、2 台に届くこと。

    for (size_t i = 0U; i < 2U; i++)
    {
        // [確認_正常系 回数=PARAM*2] - 受信役に届いたメッセージが、送った順と一致すること。(欠落と重複がないことの確認)
        EXPECT_EQ(sent_messages(), received_messages(i));

        // [確認_正常系 回数=PARAM*2] - 切断の通知がないこと。
        EXPECT_EQ(0U, snapshot(i).disconnected);
    }

    // [確認_正常系 回数=PARAM] - 受信役 1 が、鍵の確立をやり直していないこと。
    EXPECT_EQ(handshakes_before, handshakes_[1].load());
}

INSTANTIATE_TEST_SUITE_P(types, certificateGroupKeyRenewReturnPathTest,
                         testing::Values(POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST),
                         [](const testing::TestParamInfo<potr_type> &param_info)
                         {
                             return std::string((param_info.param == POTR_TYPE_MULTICAST) ? "multicast" : "broadcast");
                         });

// 配布中に加わった受信役と、開き直した受信役が、切り替えの前後の DATA を受け取ることの確認 (AC-06)
// potr-req: id=POTR-SECURITY-FUNC-020; uuid=4d4c5eac-4047-4837-a347-5b8a7d9b7e27
TEST_F(certificateGroupKeyRenewTest, receiver_joining_during_distribution_receives_data_before_and_after_switch)
{
    // Arrange
    // [状態] - 切り替えの期限となる health_timeout を 30 秒とする。
    global_.udp_health_timeout = porter_test_time_setting_ms(30000U);
    ASSERT_EQ(POTR_OK, open_sender()); // [状態確認] - open_sender() の戻り値が POTR_OK であること。

    for (size_t i = 0U; i < 2U; i++)
    {
        ASSERT_EQ(POTR_OK, open_receiver(i, "client")); // [状態確認] - open_receiver() の戻り値が POTR_OK であること。
        ASSERT_TRUE(send_until_received(i, "ready"));   // [状態確認] - 受信役に "ready" が届くこと。
    }

    // [状態] - 受信役 0 の KEY_ACK を失わせて、鍵を配っている状態を続ける。
    acknowledgement_losses_[0].store(kLoseAll);
    is_armed_.store(1U);

    // [状態確認] - potr_service_renew_group_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_renew_group_key(sending_));

    // [状態確認] - 送信役が次の鍵を配っている状態になること。
    ASSERT_TRUE(wait_for([&] { return is_distributing(); }));

    /* 返信の前に閉じた受信役は、閉じたことが送信役へ伝わらないため、切り替えの期限まで待つ相手に残る。 */
    // [状態確認] - 受信役 1 の返信が送信役へ届き、返信を待つ相手が受信役 0 だけになること。
    ASSERT_TRUE(wait_for([&] { return waiting_receiver_count() == 1U; }));

    // Pre-Assert

    // Act
    const int close_ret = close_receiver(1U); // [手順] - 配布中に受信役 1 を閉じ、開き直す。
    const int reopen_ret = open_receiver(1U, "client");
    const int join_ret = open_receiver(2U, "client"); // [手順] - 配布中に受信役 2 を加える。
    const bool reopened_before = send_until_received(1U, "before");
    const bool joined_before = send_until_received(2U, "before");
    const unsigned key_before = current_key();
    acknowledgement_losses_[0].store(0U); // [手順] - 受信役 0 の KEY_ACK を戻し、切り替えを待つ。
    const bool switched = wait_for([&] { return current_key() == 2U; });
    start_sending();
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    stop_sending();
    const bool arrived = wait_for_last_message(0U) && wait_for_last_message(1U) && wait_for_last_message(2U);

    // Assert
    EXPECT_EQ(POTR_OK, close_ret);  // [確認_正常系] - close_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, reopen_ret); // [確認_正常系] - reopen_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, join_ret);   // [確認_正常系] - join_ret が POTR_OK であること。
    EXPECT_TRUE(reopened_before);   // [確認_正常系] - 開き直した受信役 1 に、切り替えの前の DATA が届くこと。
    EXPECT_TRUE(joined_before);     // [確認_正常系] - 加わった受信役 2 に、切り替えの前の DATA が届くこと。
    EXPECT_EQ(1U, key_before);      // [確認_正常系] - その時点の送信役の鍵の番号が 1 であること。
    EXPECT_TRUE(switched);          // [確認_正常系] - 送信役の鍵の番号が 2 になること。
    EXPECT_TRUE(arrived);           // [確認_正常系] - 全員に最後のメッセージが届くこと。

    for (size_t i = 0U; i < 3U; i++)
    {
        // [確認_正常系 回数=3] - 切り替えの後に送ったメッセージが、欠落なく届くこと。
        EXPECT_EQ(sent_messages(), received_messages(i));
    }
}

// 配布中に何度求めても、切り替えの後に 1 回だけ鍵を替えることの確認 (AC-06)
// potr-req: id=POTR-SECURITY-FUNC-017; uuid=51aa870b-c12e-43ab-967f-038b0c618785
TEST_F(certificateGroupKeyRenewTest, requests_during_distribution_are_merged_into_one)
{
    // Arrange
    // [状態] - 切り替えの期限となる health_timeout を 30 秒とする。
    global_.udp_health_timeout = porter_test_time_setting_ms(30000U);
    ASSERT_EQ(POTR_OK, open_sender());               // [状態確認] - open_sender() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, open_receiver(0U, "client")); // [状態確認] - open_receiver() の戻り値が POTR_OK であること。
    ASSERT_TRUE(send_until_received(0U, "ready"));   // [状態確認] - 受信役に "ready" が届くこと。

    // [状態] - 受信役 0 の KEY_ACK を失わせて、鍵を配っている状態を続ける。
    acknowledgement_losses_[0].store(kLoseAll);
    is_armed_.store(1U);

    // [状態確認] - 1 回目の potr_service_renew_group_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_renew_group_key(sending_));

    // [状態確認] - 送信役が次の鍵を配っている状態になること。
    ASSERT_TRUE(wait_for([&] { return is_distributing(); }));

    // Pre-Assert

    // Act
    std::vector<int> renew_rets;

    for (int i = 0; i < 3; i++)
    {
        // [手順] - 配布中に、50 ミリ秒の間隔で 3 回、potr_service_renew_group_key(sending_) を呼び出す。
        renew_rets.push_back(potr_service_renew_group_key(sending_));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    const unsigned key_during = current_key();
    acknowledgement_losses_[0].store(0U); // [手順] - 受信役 0 の KEY_ACK を戻し、切り替えを待つ。
    const bool replaced = wait_for([&] { return current_key() == 3U; });
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    const unsigned key_after = current_key();

    // Assert
    // [確認_正常系] - 配布中の 3 回の戻り値が、どれも POTR_OK であること。
    EXPECT_EQ(std::vector<int>(3U, POTR_OK), renew_rets);
    EXPECT_EQ(1U, key_during); // [確認_正常系] - 配布中の鍵の番号が 1 のままであること。
    EXPECT_TRUE(replaced);     // [確認_正常系] - 切り替えの後に、もう 1 回鍵を替えて番号が 3 になること。
    EXPECT_EQ(3U, key_after);  // [確認_正常系] - それ以上は鍵を替えないこと。
}

// 配布中にサービスを閉じても、配布の期限を待たずに終わることの確認 (AC-06)
// potr-req: id=POTR-SECURITY-FUNC-017; uuid=51aa870b-c12e-43ab-967f-038b0c618785
TEST_F(certificateGroupKeyRenewTest, close_during_distribution_does_not_wait_for_deadline)
{
    // Arrange
    // [状態] - 切り替えの期限となる health_timeout を 20 秒とする。
    global_.udp_health_timeout = porter_test_time_setting_ms(20000U);
    ASSERT_EQ(POTR_OK, open_sender());               // [状態確認] - open_sender() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, open_receiver(0U, "client")); // [状態確認] - open_receiver() の戻り値が POTR_OK であること。

    // [状態確認] - 受信役が接続を通知してから送信を始められること。
    ASSERT_TRUE(wait_for([] { return snapshot(0U).connected != 0U; }));
    size_t accepted = 0U;
    ASSERT_TRUE(send_until_received(0U, "ready", 10000, &accepted)); // [状態確認] - 受信役に "ready" が届くこと。

    // [状態] - 受信役 0 の KEY_ACK を失わせて、鍵を配っている状態を続ける。
    acknowledgement_losses_[0].store(kLoseAll);
    is_armed_.store(1U);

    // [状態確認] - potr_service_renew_group_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_renew_group_key(sending_));

    // [状態確認] - 送信役が次の鍵を配っている状態になること。
    ASSERT_TRUE(wait_for([&] { return is_distributing(); }));

    // Pre-Assert

    // Act
    const auto started = std::chrono::steady_clock::now();
    const int close_ret = close_sender(); // [手順] - 配布中に送信役を閉じる。
    const auto elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();

    // [手順] - 確認が済んだデータの通知が、受信役のコールバックまで終わるのを待つ。
    (void)wait_for([accepted] { return snapshot(0U).data.size() >= accepted; });

    // Assert
    EXPECT_EQ(POTR_OK, close_ret); // [確認_正常系] - close_ret が POTR_OK であること。
    EXPECT_GT(10000, elapsed_ms);  // [確認_正常系] - 閉じる処理が 10 秒以内に終わること。

    // [確認_正常系] - 接続後に送信に成功した "ready" が、再試行を含めて全件届くこと。
    EXPECT_EQ(std::vector<std::string>(accepted, "ready"), snapshot(0U).data);
}

// 失効リストを読めないときは、前回の失効リストで確かめ直すことの確認 (AC-08)
// potr-req: id=POTR-SECURITY-FUNC-019; uuid=40057e69-90f4-4db7-b5a0-4effc8ba1118
TEST_F(certificateGroupKeyRenewTest, previous_revocation_list_is_used_when_file_is_unreadable)
{
    // Arrange
    // [状態] - 送信役に、どの受信役も登録していない失効リストを設定する。
    revocation_file revocations(data_directory(), "crl.pem");
    sender_->definition.crl_file = revocations.c_str();
    ASSERT_EQ(POTR_OK, open_sender());               // [状態確認] - open_sender() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, open_receiver(0U, "client")); // [状態確認] - open_receiver() の戻り値が POTR_OK であること。
    ASSERT_TRUE(send_until_received(0U, "ready"));   // [状態確認] - 受信役に "ready" が届くこと。
    revocations.remove();                            // [状態] - 失効リストのファイルを削除する。

    // Pre-Assert

    // Act
    // [手順] - potr_service_renew_group_key(sending_) を呼び出し、切り替えの後に "after" を送る。
    const int renew_ret = potr_service_renew_group_key(sending_);
    const bool switched = wait_for([&] { return current_key() == 2U; });
    const bool arrived = send_until_received(0U, "after");

    // Assert
    EXPECT_EQ(POTR_OK, renew_ret);            // [確認_正常系] - renew_ret が POTR_OK であること。
    EXPECT_TRUE(switched);                    // [確認_正常系] - 送信役の鍵の番号が 2 になること。
    EXPECT_TRUE(arrived);                     // [確認_正常系] - 切り替えの後の DATA が受信役 0 に届くこと。
    EXPECT_EQ(0U, snapshot(0U).disconnected); // [確認_正常系] - 切断の通知がないこと。

    // [確認_異常系] - 失効リストを読めなかったことが、診断ログに残ること。
    EXPECT_TRUE(has_trace("failed to reload the revocation list"));
}

// 更新予定を過ぎた失効リストでは全員が不合格になり、新しい失効リストを置くと通信が再開することの確認 (AC-08)
// potr-req: id=POTR-SECURITY-FUNC-019; uuid=40057e69-90f4-4db7-b5a0-4effc8ba1118
TEST_F(certificateGroupKeyRenewTest, all_receivers_are_rejected_until_expired_revocation_list_is_updated)
{
    // Arrange
    // [状態] - 受信役が切断を検出する期限となる health_timeout を 2 秒とする。
    global_.udp_health_timeout = porter_test_time_setting_ms(2000U);

    // [状態] - 送信役に、どの受信役も登録していない失効リストを設定する。
    revocation_file revocations(data_directory(), "crl.pem");
    sender_->definition.crl_file = revocations.c_str();
    ASSERT_EQ(POTR_OK, open_sender()); // [状態確認] - open_sender() の戻り値が POTR_OK であること。

    for (size_t i = 0U; i < 2U; i++)
    {
        ASSERT_EQ(POTR_OK, open_receiver(i, "client")); // [状態確認] - open_receiver() の戻り値が POTR_OK であること。
        ASSERT_TRUE(send_until_received(i, "ready"));   // [状態確認] - 受信役に "ready" が届くこと。
    }

    // [状態] - 失効リストのファイルを、次回の更新予定を過ぎたものに置き換える。
    revocations.replace("expired_crl.pem");

    // Pre-Assert

    // Act
    const int renew_ret = potr_service_renew_group_key(sending_); // [手順] - 鍵を替え、2 台の切断を待つ。
    const bool disconnected =
        wait_for([&] { return snapshot(0U).disconnected == 1U && snapshot(1U).disconnected == 1U; }, 12000);
    const bool leaked = send_until_received(0U, "rejected", 500);
    revocations.replace("crl.pem"); // [手順] - 有効な失効リストに戻し、もう一度鍵を替える。
    const int recover_ret = potr_service_renew_group_key(sending_);
    const bool recovered = send_until_received(0U, "after") && send_until_received(1U, "after");

    // Assert
    EXPECT_EQ(POTR_OK, renew_ret);   // [確認_正常系] - renew_ret が POTR_OK であること。
    EXPECT_TRUE(disconnected);       // [確認_異常系] - 2 台とも切断を通知すること。
    EXPECT_FALSE(leaked);            // [確認_異常系] - 不合格の間に送った DATA が届かないこと。
    EXPECT_EQ(POTR_OK, recover_ret); // [確認_正常系] - recover_ret が POTR_OK であること。
    EXPECT_TRUE(recovered);          // [確認_正常系] - 新しい失効リストを置いた後に、2 台とも DATA を受け取ること。

    // [確認_異常系] - 更新予定を過ぎていることが、診断ログに残ること。
    EXPECT_TRUE(has_trace("the revocation list has passed its next update time"));
}

// サービス全体の閉塞中は鍵を配らず、解除した後に 1 回だけ鍵を替えることの確認
// potr-req: id=POTR-SECURITY-FUNC-017; uuid=51aa870b-c12e-43ab-967f-038b0c618785
TEST_F(certificateGroupKeyRenewClockTest, period_elapsed_while_blocked_is_handled_once_after_unblock)
{
    // Arrange
    // [状態] - 送信役の group_key_renew_interval を 60 秒とする。
    sender_->definition.group_key_renew_interval = porter_test_time_setting_ms(static_cast<uint64_t>(kSteppedPeriodMs));
    ASSERT_EQ(POTR_OK, open_sender());               // [状態確認] - open_sender() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, open_receiver(0U, "client")); // [状態確認] - open_receiver() の戻り値が POTR_OK であること。
    ASSERT_TRUE(send_until_received(0U, "ready"));   // [状態確認] - 受信役に "ready" が届くこと。

    // Pre-Assert

    // Act
    // [手順] - サービス全体を閉塞し、時計を 2 周期より長い 130 秒進め、500 ミリ秒の間、鍵が替わらないことを確かめる。
    const int block_ret = potr_service_block(sending_, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
    const unsigned key_at_block = current_key();
    const int renew_ret = potr_service_renew_group_key(sending_);
    clock_.advance(kSteppedPeriodMs * 2 + 10000);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    const unsigned key_during_block = current_key();

    // [手順] - 閉塞を解除し、鍵が替わるまで最長 10 秒待つ。次の周期が来るのは、それより 40 秒以上後である。
    const int unblock_ret = potr_service_unblock(sending_, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
    const bool switched = wait_for([&] { return current_key() != key_during_block; });
    const unsigned key_after_unblock = current_key();
    const bool arrived = send_until_received(0U, "after");

    // Assert
    EXPECT_EQ(POTR_OK, block_ret);                       // [確認_正常系] - block_ret が POTR_OK であること。
    EXPECT_EQ(POTR_ERR_BLOCKED, renew_ret);              // [確認_異常系] - renew_ret が POTR_ERR_BLOCKED であること。
    EXPECT_EQ(key_at_block, key_during_block);           // [確認_正常系] - 閉塞中に鍵の番号が変わらないこと。
    EXPECT_EQ(POTR_OK, unblock_ret);                     // [確認_正常系] - unblock_ret が POTR_OK であること。
    EXPECT_TRUE(switched);                               // [確認_正常系] - 次の周期を待たずに鍵が替わること。
    EXPECT_EQ(key_during_block + 1U, key_after_unblock); // [確認_正常系] - 鍵の番号が 1 だけ進むこと。
    EXPECT_TRUE(arrived);                                // [確認_正常系] - 解除の後の DATA が受信役 0 に届くこと。
}

// 証明書方式の一対多の送信役ではないサービスと、無効なハンドルでの戻り値の確認
// potr-req: id=POTR-SECURITY-FUNC-017; uuid=51aa870b-c12e-43ab-967f-038b0c618785
TEST_F(certificateGroupKeyRenewTest, request_is_rejected_where_it_has_no_effect)
{
    // Arrange
    ASSERT_EQ(POTR_OK, open_receiver(0U, "client")); // [状態確認] - open_receiver() の戻り値が POTR_OK であること。

    // [状態] - 暗号化しない multicast の送信役を開く。
    sender_->definition.auth = POTR_AUTH_PSK;
    sender_->definition.cert_file = nullptr;
    sender_->definition.key_file = nullptr;
    sender_->definition.ca_file = nullptr;
    sender_->definition.peer_names = nullptr;
    sender_->definition.peer_name_count = 0U;
    ASSERT_EQ(POTR_OK, open_sender()); // [状態確認] - open_sender() の戻り値が POTR_OK であること。
    potr_context *closed = sending_;

    // Pre-Assert

    // Act
    const int null_ret = potr_service_renew_group_key(nullptr);           // [手順] - NULL のハンドルで呼び出す。
    const int receiver_ret = potr_service_renew_group_key(receivers_[0]); // [手順] - 証明書方式の受信役で呼び出す。
    const int plain_ret = potr_service_renew_group_key(sending_);         // [手順] - 証明書方式でない送信役で呼び出す。
    (void)close_sender();
    const int closed_ret = potr_service_renew_group_key(closed); // [手順] - 閉じたハンドルで呼び出す。

    // Assert
    // [確認_異常系] - null_ret が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_ret);
    EXPECT_EQ(POTR_ERR_UNSUPPORTED, receiver_ret); // [確認_異常系] - receiver_ret が POTR_ERR_UNSUPPORTED であること。
    EXPECT_EQ(POTR_ERR_UNSUPPORTED, plain_ret);    // [確認_異常系] - plain_ret が POTR_ERR_UNSUPPORTED であること。

    // [確認_異常系] - closed_ret が POTR_ERR_INVALID_HANDLE であること。
    EXPECT_EQ(POTR_ERR_INVALID_HANDLE, closed_ret);
}
