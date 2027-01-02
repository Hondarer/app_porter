#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
    #include <cplat/base/windows_sdk.h>
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <porter.h>
#include <porter_child_process_test.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <cplat/crt/string.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <ostream>
#include <string>
#include <thread>
#include <vector>

using namespace testing;

namespace
{

constexpr int kMessageCount = 20; /* 1 回の確認で送る件数。 */

std::mutex s_mutex;
std::condition_variable s_changed;
std::vector<std::string> s_received[2]; /* 受信者ごとの、届いたデータの列。 */

template <int Receiver> void record_data(int64_t, potr_peer_id, potr_event event, const void *data, size_t size)
{
    if (event == POTR_EVENT_DATA)
    {
        std::lock_guard<std::mutex> lock(s_mutex);

        s_received[Receiver].push_back(std::string(static_cast<const char *>(data), size));
        s_changed.notify_all();
    }
}

void ignore_event(int64_t, potr_peer_id, potr_event, const void *, size_t) {}

void clear_received()
{
    std::lock_guard<std::mutex> lock(s_mutex);

    s_received[0].clear();
    s_received[1].clear();
}

/* 受信者に count 件が届くまで、最長 10 秒待ち、その時点の列を返す。 */
std::vector<std::string> wait_for_data(int receiver, size_t count)
{
    std::unique_lock<std::mutex> lock(s_mutex);

    s_changed.wait_for(lock, std::chrono::seconds(10), [&] { return s_received[receiver].size() >= count; });

    return s_received[receiver];
}

/* first から count 件の、送るデータの列を返す。 */
std::vector<std::string> make_messages(int first, int count)
{
    std::vector<std::string> messages;

    for (int i = 0; i < count; i++)
    {
        messages.push_back("message-" + std::to_string(first + i));
    }

    return messages;
}

/** テストが途中で終わった場合も、サービスを閉じます。 */
struct service_handle
{
    potr_context *value = nullptr;

    service_handle() = default;
    service_handle(const service_handle &) = delete;
    service_handle &operator=(const service_handle &) = delete;

    ~service_handle()
    {
        (void)close(); // 後始末のため、戻り値は明示的に破棄する。
    }

    int close()
    {
        potr_context *handle = value;

        value = nullptr;

        return (handle != nullptr) ? potr_service_close(handle) : POTR_OK;
    }
};

bool is_multicast(potr_type type)
{
    return type == POTR_TYPE_MULTICAST || type == POTR_TYPE_MULTICAST_RAW;
}

bool is_broadcast(potr_type type)
{
    return type == POTR_TYPE_BROADCAST || type == POTR_TYPE_BROADCAST_RAW;
}

bool is_group(potr_type type)
{
    return type == POTR_TYPE_UNICAST_RAW_GROUP;
}

/**
 * GROUP の 2 つの局の間の中継役です。
 * 自局のアドレスとして確実に使えるのは 127.0.0.1 だけのため、2 つの局をどちらも 127.0.0.1 の別々のポートで開き、
 * 受け取る局 (receiver_port) からは送る局が 127.0.0.2 に、送る局 (sender_port) からは受け取る局が 127.0.0.3 に見えるようにします。
 */
class group_relay
{
  public:
    group_relay(uint16_t receiver_port, uint16_t sender_port)
        : ports_{cplat_hton16(receiver_port), cplat_hton16(sender_port), 0U, 0U}
    {
    }

    group_relay(const group_relay &) = delete;
    group_relay &operator=(const group_relay &) = delete;

    ~group_relay()
    {
        stopping_.store(1);

        if (worker_.joinable())
        {
            worker_.join();
        }

        for (cplat_socket socket : sockets_)
        {
            if (socket != CPLAT_INVALID_SOCKET)
            {
                cplat_socket_close(socket);
            }
        }
    }

    bool start()
    {
        const uint32_t addresses[2] = {0x7F000002U, 0x7F000003U};

        for (int i = 0; i < 2; i++)
        {
            cplat_ipv4_endpoint endpoint = {};

            endpoint.address = cplat_hton32(addresses[i]);
            endpoint.port = ports_[static_cast<size_t>(i)];

            if (cplat_socket_open(CPLAT_SOCKET_UDP, &sockets_[i], nullptr) != CPLAT_OK ||
                cplat_socket_bind(sockets_[i], &endpoint, nullptr) != CPLAT_OK ||
                cplat_socket_set_nonblocking(sockets_[i], 1, nullptr) != CPLAT_OK)
            {
                return false;
            }
        }

        worker_ = std::thread(&group_relay::serve, this);

        return true;
    }

  private:
    /* sockets_[i] で受けたデータグラムを、反対側のソケットから、反対側の局へ渡す。 */
    void serve()
    {
        std::vector<uint8_t> buffer(65536U);

        while (stopping_.load() == 0)
        {
            unsigned char ready[2] = {0U, 0U};

            if (cplat_socket_wait_readable_multi(sockets_, 2U, cplat_timespan{0, 10000000}, ready, nullptr) != CPLAT_OK)
            {
                continue;
            }

            for (int i = 0; i < 2; i++)
            {
                cplat_ipv4_endpoint destination = {};
                size_t received = 0U;
                size_t sent = 0U;

                if (ready[i] == 0U || cplat_socket_recvfrom(sockets_[i], buffer.data(), buffer.size(), nullptr,
                                                            &received, nullptr) != CPLAT_OK)
                {
                    continue;
                }

                destination.address = cplat_hton32(0x7F000001U);
                destination.port = ports_[static_cast<size_t>(1 - i)];

                /* 渡せなかったデータグラムは、失われたものとして扱う。 */
                (void)cplat_socket_sendto(sockets_[1 - i], buffer.data(), received, &destination, &sent, nullptr);
            }
        }
    }

    std::thread worker_;
    std::atomic<int64_t> stopping_{0};
    cplat_socket sockets_[2] = {CPLAT_INVALID_SOCKET, CPLAT_INVALID_SOCKET};
    std::array<uint16_t, 4> ports_; /* ネットワーク バイト オーダー。後半の 2 個は使わない。 */
};

/** ループバックだけを使う、送信者と受信者 (GROUP では、2 つの局とその間の中継役) の設定です。 */
struct loopback_services
{
    potr_global_config global = {};
    potr_service_def definition = {};
    potr_service_def group_sender = {}; /* GROUP で、送る局の設定。ほかの種別では使わない。 */
    potr_member_def members[2] = {};
    potr_member_def sender_members[2] = {};
    std::unique_ptr<group_relay> relay;

    loopback_services(potr_type type, uint16_t dst_port, uint16_t src_port, int path_count)
    {
        const char *const addresses[2] = {"127.0.0.1", "127.0.0.2"};

        porter_test_init_global_time_settings(global);
        porter_test_init_service_time_settings(definition);
        global.window_size = 16U;
        global.max_payload = 1376U;
        global.max_message_size = 8192U;
        global.send_queue_depth = 64U;
        definition.service_id = 7601;
        definition.type = type;

        if (is_group(type))
        {
            global.udp_health_interval = porter_test_time_setting_ms(200U);
            global.udp_health_timeout = porter_test_time_setting_ms(20000U);

            for (uint32_t i = 0U; i < 2U; i++)
            {
                members[i].member_id = i + 1U;
                sender_members[i].member_id = i + 1U;
            }

            members[0].addr[0] = "127.0.0.1";
            members[1].addr[0] = "127.0.0.2";
            sender_members[0].addr[0] = "127.0.0.3";
            sender_members[1].addr[0] = "127.0.0.1";
            definition.port = dst_port;
            definition.members = members;
            definition.member_count = 2U;
            group_sender = definition;
            group_sender.port = src_port;
            group_sender.members = sender_members;
            relay = std::make_unique<group_relay>(dst_port, src_port);
            return;
        }

        definition.dst_port = dst_port;
        definition.src_port = src_port;

        for (int i = 0; i < path_count; i++)
        {
            cplat_strcpy(definition.src_addr[i], sizeof(definition.src_addr[i]), addresses[i]);

            if (!is_multicast(type) && !is_broadcast(type))
            {
                cplat_strcpy(definition.dst_addr[i], sizeof(definition.dst_addr[i]), addresses[i]);
            }
        }

        if (is_multicast(type))
        {
            definition.ttl = 1U;
            cplat_strcpy(definition.multicast_group, sizeof(definition.multicast_group), "239.255.76.1");
        }

        if (is_broadcast(type))
        {
            cplat_strcpy(definition.broadcast_addr, sizeof(definition.broadcast_addr), "127.255.255.255");
        }
    }

    loopback_services(const loopback_services &) = delete;
    loopback_services &operator=(const loopback_services &) = delete;

    /* GROUP で、局の間の中継を始める。ほかの種別では何もしない。 */
    bool start_relay()
    {
        return relay == nullptr || relay->start();
    }

    /* 受信者を開く。GROUP では、メンバー 1 の局を開く。 */
    int open_receiver(service_handle &handle, potr_recv_fn callback)
    {
        const bool group = is_group(definition.type);

        return potr_service_open(&global, &definition, group ? POTR_ROLE_MEMBER : POTR_ROLE_RECEIVER, group ? 1U : 0U,
                                 nullptr, 0U, nullptr, 0U, callback, &handle.value, nullptr);
    }

    /* 送信者を開く。GROUP では、メンバー 2 の局を開く。 */
    int open_sender(service_handle &handle)
    {
        const bool group = is_group(definition.type);

        return potr_service_open(&global, group ? &group_sender : &definition,
                                 group ? POTR_ROLE_MEMBER : POTR_ROLE_SENDER, group ? 2U : 0U, nullptr, 0U, nullptr, 0U,
                                 group ? ignore_event : nullptr, &handle.value, nullptr);
    }
};

/* 1 件ずつ、受信者 receiver_count 個のすべてに届くまで待ちながら送り、失敗した送信の数を返す。 */
int send_messages(potr_context *sender, potr_peer_id target, const std::vector<std::string> &messages,
                  size_t already_received, int receiver_count)
{
    int failures = 0;

    for (size_t i = 0U; i < messages.size(); i++)
    {
        if (potr_service_send(sender, target, messages[i].data(), messages[i].size(), POTR_SEND_BLOCKING, nullptr) !=
            POTR_OK)
        {
            failures++;
        }

        for (int receiver = 0; receiver < receiver_count; receiver++)
        {
            if (wait_for_data(receiver, already_received + i + 1U).size() < already_received + i + 1U)
            {
                return failures + 1;
            }
        }
    }

    return failures;
}

/** porter-test の子プロセスです。テストが途中で終わった場合も終了させます。 */
struct child_process
{
    AsyncProcessHandle handle;

    child_process() = default;
    child_process(const child_process &) = delete;
    child_process &operator=(const child_process &) = delete;

    ~child_process()
    {
        kill();
    }

    bool start(const std::vector<std::string> &arguments)
    {
        const std::string workspace = findWorkspaceRoot();
        ProcessOptions options;
#if defined(PLATFORM_LINUX)
        const std::string command = workspace + "/app/porter/prod/cbin/porter-test";
        std::string library_path;

        for (const char *app : {"porter", "cplat", "cjson", "zlib", "openssl"})
        {
            library_path += workspace + "/app/" + app + "/prod/lib:";
        }

        options.env_set["LD_LIBRARY_PATH"] = library_path;
#elif defined(PLATFORM_WINDOWS)
        const std::string command = workspace + "\\app\\porter\\prod\\cbin\\porter-test.exe";
        std::string library_path;

        for (const char *app : {"porter", "cplat", "cjson", "zlib", "openssl"})
        {
            library_path += workspace + "\\app\\" + app + "\\prod\\lib;";
        }

        std::vector<char> current(32768U, '\0');
        GetEnvironmentVariableA("PATH", current.data(), static_cast<DWORD>(current.size()));
        options.env_set["PATH"] = library_path + current.data();
#endif /* PLATFORM_ */
        handle = startProcessAsync(command, arguments, options);

        return handle != nullptr;
    }

    /* 起動している場合に強制終了し、終了するまで待つ。 */
    void kill()
    {
        if (handle != nullptr)
        {
            killProcess(handle);
            waitForExit(handle, 20000);
            handle = nullptr;
        }
    }
};

/** 2 つ目を開くサービスの種別と役割です。 */
struct in_use_case
{
    const char *name;
    potr_type type;
    int duplicates_sender; /**< 送信者の 2 つ目を開くなら 1、受信者 (GROUP では受け取る局) の 2 つ目を開くなら 0。 */
};

void PrintTo(const in_use_case &value, std::ostream *output);
void PrintTo(const in_use_case &value, std::ostream *output)
{
    *output << "name: " << value.name;
}

/** 通信種別です。 */
struct type_case
{
    const char *name;
    potr_type type;
    int _pad;
};

void PrintTo(const type_case &value, std::ostream *output);
void PrintTo(const type_case &value, std::ostream *output)
{
    *output << "name: " << value.name;
}

} // namespace

class porterSendRecvPortInUseTest : public TestWithParam<in_use_case>
{
};

// 使用中のアドレスとポートでは 2 つ目を開けず、1 つ目の送受信が続き、1 つ目を閉じるとすぐに開けることの確認
// potr-req: id=POTR-SERVICE-FUNC-024; uuid=0a97a0f2-0b59-42a7-a1aa-16b0926d6161
TEST_P(porterSendRecvPortInUseTest, second_open_fails_and_first_keeps_working)
{
    // Arrange
    const in_use_case &param = GetParam();
    std::vector<uint16_t> ports;

    // [状態] - 宛先と送信元のポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));

    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    loopback_services services(param.type, ports[0], ports[1], 1);
    service_handle receiver;
    service_handle sender;
    service_handle duplicate;
    const std::vector<std::string> before = make_messages(0, kMessageCount);
    const std::vector<std::string> after = make_messages(kMessageCount, kMessageCount);
    const potr_peer_id target = is_group(param.type) ? POTR_PEER_ALL : POTR_PEER_NA;
    std::vector<std::string> expected = before;
    expected.insert(expected.end(), after.begin(), after.end());
    clear_received();
    ASSERT_TRUE(services.start_relay()); // [状態確認] - services.start_relay() の戻り値が true であること。

    // [状態] - 受信者 (GROUP ではメンバー 1) と、src_port を固定した送信者 (GROUP ではメンバー 2) を開く。
    // [状態確認] - open_receiver() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, services.open_receiver(receiver, record_data<0>));

    // [状態確認] - open_sender() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, services.open_sender(sender));

    // [状態] - 20 件を送って届くまで待つ。
    // [状態確認] - send_messages() の戻り値が 0 であること。
    ASSERT_EQ(0, send_messages(sender.value, target, before, 0U, 1));
    const auto open_duplicate = [&]
    {
        return (param.duplicates_sender != 0) ? services.open_sender(duplicate)
                                              : services.open_receiver(duplicate, ignore_event);
    };

    // Pre-Assert

    // Act
    const int second_ret = open_duplicate(); // [手順] - 1 つ目を開いたまま、同じ設定の 2 つ目を開く。

    // [手順] - 1 つ目で、続きの 20 件を送る。
    const int send_failures = send_messages(sender.value, target, after, before.size(), 1);
    const std::vector<std::string> received = wait_for_data(0, expected.size());

    // [手順] - 1 つ目を閉じ、待たずに 2 つ目を開き直す。
    const int first_close_ret = (param.duplicates_sender != 0) ? sender.close() : receiver.close();
    const int reopen_ret = open_duplicate();

    // Assert
    EXPECT_EQ(POTR_ERR_IO, second_ret); // [確認_異常系 回数=PARAM] - second_ret が POTR_ERR_IO であること。
    EXPECT_EQ(0, send_failures);        // [確認_正常系 回数=PARAM] - send_failures が 0 であること。

    // [確認_正常系 回数=PARAM] - 1 つ目の受信者に、2 つ目を開く前と後の 40 件が、送った順にすべて届いていること。
    EXPECT_EQ(expected, received);
    EXPECT_EQ(POTR_OK, first_close_ret); // [確認_正常系 回数=PARAM] - first_close_ret が POTR_OK であること。

    // [確認_正常系 回数=PARAM] - reopen_ret が POTR_OK であること。(閉じた直後に開けることの確認)
    EXPECT_EQ(POTR_OK, reopen_ret);
}

INSTANTIATE_TEST_SUITE_P(Types, porterSendRecvPortInUseTest,
                         Values(in_use_case{"unicast_receiver", POTR_TYPE_UNICAST, 0},
                                in_use_case{"unicast_raw_receiver", POTR_TYPE_UNICAST_RAW, 0},
                                in_use_case{"unicast_raw_group_member", POTR_TYPE_UNICAST_RAW_GROUP, 0},
                                in_use_case{"unicast_sender", POTR_TYPE_UNICAST, 1},
                                in_use_case{"unicast_raw_sender", POTR_TYPE_UNICAST_RAW, 1},
                                in_use_case{"multicast_sender", POTR_TYPE_MULTICAST, 1},
                                in_use_case{"multicast_raw_sender", POTR_TYPE_MULTICAST_RAW, 1},
                                in_use_case{"broadcast_sender", POTR_TYPE_BROADCAST, 1},
                                in_use_case{"broadcast_raw_sender", POTR_TYPE_BROADCAST_RAW, 1}),
                         [](const TestParamInfo<in_use_case> &param_info)
                         { return std::string(param_info.param.name); });

class porterSendRecvSharedReceiverTest : public TestWithParam<type_case>
{
};

// 1 台で 2 つ開いた片方向の受信者の両方に、全件が届くことの確認
// potr-req: id=POTR-SERVICE-FUNC-025; uuid=a422b912-bfef-4472-a61f-5ac4625fbc8f
TEST_P(porterSendRecvSharedReceiverTest, both_receivers_get_every_message)
{
    // Arrange
    std::vector<uint16_t> ports;

    // [状態] - 宛先と送信元のポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));

    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    loopback_services services(GetParam().type, ports[0], ports[1], 1);
    service_handle receivers[2];
    service_handle sender;
    const std::vector<std::string> messages = make_messages(0, kMessageCount);
    clear_received();

    // Pre-Assert

    // Act
    // [手順] - 同じ設定の受信者を 2 つ開く。
    const int first_ret = services.open_receiver(receivers[0], record_data<0>);
    const int second_ret = services.open_receiver(receivers[1], record_data<1>);

    // [手順] - 送信者を開き、20 件を送る。
    // [状態確認] - open_sender() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, services.open_sender(sender));
    const int send_failures = send_messages(sender.value, POTR_PEER_NA, messages, 0U, 2);

    // Assert
    EXPECT_EQ(POTR_OK, first_ret);  // [確認_正常系 回数=PARAM] - first_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, second_ret); // [確認_正常系 回数=PARAM] - second_ret が POTR_OK であること。
    EXPECT_EQ(0, send_failures);    // [確認_正常系 回数=PARAM] - send_failures が 0 であること。

    // [確認_正常系 回数=PARAM] - 1 つ目の受信者に 20 件が届くこと。
    EXPECT_EQ(messages, wait_for_data(0, kMessageCount));

    // [確認_正常系 回数=PARAM] - 2 つ目の受信者に 20 件が届くこと。
    EXPECT_EQ(messages, wait_for_data(1, kMessageCount));
}

INSTANTIATE_TEST_SUITE_P(Types, porterSendRecvSharedReceiverTest,
                         Values(type_case{"multicast", POTR_TYPE_MULTICAST, 0},
                                type_case{"multicast_raw", POTR_TYPE_MULTICAST_RAW, 0},
                                type_case{"broadcast", POTR_TYPE_BROADCAST, 0},
                                type_case{"broadcast_raw", POTR_TYPE_BROADCAST_RAW, 0}),
                         [](const TestParamInfo<type_case> &param_info) { return std::string(param_info.param.name); });

class porterSendRecvFixedSourcePortTest : public TestWithParam<type_case>
{
};

// 2 経路で src_port を固定した片方向の送信者が開け、全件が届くことの確認
TEST_P(porterSendRecvFixedSourcePortTest, two_path_sender_delivers_every_message)
{
    // Arrange
    std::vector<uint16_t> ports;

    // [状態] - 宛先と送信元のポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));

    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    loopback_services services(GetParam().type, ports[0], ports[1], 2);
    service_handle receiver;
    service_handle sender;
    const std::vector<std::string> messages = make_messages(0, kMessageCount);
    clear_received();

    // [状態] - 127.0.0.1 と 127.0.0.2 の 2 経路の受信者を開く。
    // [状態確認] - open_receiver() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, services.open_receiver(receiver, record_data<0>));

    // Pre-Assert

    // Act
    // [手順] - 127.0.0.1 と 127.0.0.2 の 2 経路で同じ src_port を使う送信者を開く。
    const int open_ret = services.open_sender(sender);
    ASSERT_EQ(POTR_OK, open_ret); // [確認_正常系 回数=PARAM] - open_ret が POTR_OK であること。
    const int send_failures = send_messages(sender.value, POTR_PEER_NA, messages, 0U, 1); // [手順] - 20 件を送る。

    // Assert
    EXPECT_EQ(0, send_failures); // [確認_正常系 回数=PARAM] - send_failures が 0 であること。

    // [確認_正常系 回数=PARAM] - 受信者に、20 件が送った順に 1 回ずつ届くこと。
    EXPECT_EQ(messages, wait_for_data(0, kMessageCount));
}

INSTANTIATE_TEST_SUITE_P(Types, porterSendRecvFixedSourcePortTest,
                         Values(type_case{"multicast", POTR_TYPE_MULTICAST, 0},
                                type_case{"multicast_raw", POTR_TYPE_MULTICAST_RAW, 0},
                                type_case{"broadcast", POTR_TYPE_BROADCAST, 0},
                                type_case{"broadcast_raw", POTR_TYPE_BROADCAST_RAW, 0}),
                         [](const TestParamInfo<type_case> &param_info) { return std::string(param_info.param.name); });

// 別のプロセスが使っているポートでは開けずに理由を記録し、そのプロセスの強制終了の直後に開けることの確認
// potr-req: id=POTR-SERVICE-FUNC-024; uuid=0a97a0f2-0b59-42a7-a1aa-16b0926d6161
TEST(porterSendRecvPortInUseProcessTest, port_is_available_right_after_owner_is_killed)
{
    // Arrange
    const uint16_t port = allocateTestPort();
    ASSERT_NE(0U, port); // [状態確認] - allocateTestPort() の戻り値が 0 以外であること。

    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    PorterConfigBuilder config;

    // [状態] - 127.0.0.1 の払い出したポートを使う unicast サービスを定義する。
    const std::string config_path = config.addUnicastService(10, port).build();
    child_process owner;
    child_process second;

    // [状態] - 1 つ目の受信者のプロセスを起動し、受信を始めるまで待つ。
    // [状態確認] - owner.start() の戻り値が true であること。
    ASSERT_TRUE(owner.start({"receiver", "-l", "ERROR", config_path, "10"}));

    // [状態確認] - "受信待機中" を待つ waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(owner.handle, "受信待機中", 10000));

    // Pre-Assert

    // Act
    // [手順] - 同じ設定の 2 つ目の受信者のプロセスを起動し、終了を待つ。
    const bool second_started = second.start({"receiver", "-l", "ERROR", config_path, "10"});
    if (second_started)
    {
        waitForExit(second.handle, 10000);
    }

    const std::string second_output = second_started ? getStdout(second.handle) : std::string();
    const std::string second_error = second_started ? getStderr(second.handle) : std::string();

    // [手順] - 1 つ目の受信者のプロセスを強制終了し、待たずに同じポートのサービスを開く。
    owner.kill();
    potr_context *handle = nullptr;
    const int reopen_ret = potr_service_open_from_config(config_path.c_str(), 10, POTR_ROLE_RECEIVER, 0U, nullptr, 0U,
                                                         nullptr, 0U, ignore_event, &handle);

    // Assert
    EXPECT_TRUE(second_started); // [確認_異常系] - second_started が true であること。

    // [確認_異常系] - 2 つ目のプロセスの標準エラー出力に、サービスを開けなかったことが表示されること。
    EXPECT_THAT(second_error, HasSubstr("エラー: サービス 10 を開けませんでした"));

    // [確認_異常系] - 2 つ目のプロセスの標準出力に "受信待機中" が含まれないこと。
    EXPECT_THAT(second_output, Not(HasSubstr("受信待機中")));

    // [確認_異常系] - 2 つ目のプロセスの記録に、サービス ID、アドレス、ポートと OS のエラー番号が含まれること。
    EXPECT_THAT(second_error,
                HasSubstr("bind failed (service_id=10 addr=127.0.0.1 port=" + std::to_string(port) + "): domain="));
    EXPECT_THAT(second_error, HasSubstr("code=")); // [確認_異常系] - 記録に "code=" が含まれること。

    // [確認_正常系] - 強制終了の直後の potr_service_open_from_config() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, reopen_ret);

    // [確認_正常系] - potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, (handle != nullptr) ? potr_service_close(handle) : POTR_ERR_UNKNOWN);
}
