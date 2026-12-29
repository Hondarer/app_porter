#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <porter/porter_result.h>
#include <cplat/compress/compress.h>
#include <cplat/crt/stdlib.h>
#include <cplat/crt/string.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <ostream>
#include <thread>

using namespace testing;

namespace
{
constexpr size_t payload_size = 512;
constexpr size_t message_size = 8192;
constexpr size_t wire_size = offsetof(potr_packet, payload) + payload_size;

/* 受信用の領域は、max_payload がこの値より小さい場合も、この値で確保します。 */
constexpr size_t recv_payload_size = 1376;
constexpr size_t recv_wire_size = offsetof(potr_packet, payload) + recv_payload_size;
constexpr size_t compress_size = message_size;
constexpr size_t crypto_size = wire_size + POTR_CRYPTO_TAG_SIZE;

/* TCP のまとめ送り用バッファーは、上限 16 個 (POTR_SEND_BATCH_MAX_PACKETS) 分を open 時に確保します。
 * この設定では、平文側 (16 × max_payload) が max_message_size と同じサイズになります。 */
constexpr size_t batch_packets = 16;
constexpr size_t batch_plain_size = batch_packets * payload_size;
constexpr size_t batch_wire_size = batch_packets * crypto_size;
static_assert(batch_plain_size == compress_size, "まとめ送りの平文バッファーは compress_size と同じサイズの前提です");

struct allocation_probe
{
    std::thread::id owner = std::this_thread::get_id();
    size_t fail_size = 0;
    size_t fail_occurrence = 0;
    size_t matching_calls = 0;
    size_t failures = 0;
    size_t allocated = 0;
    size_t freed = 0;
    size_t overflow = 0;
    std::array<void *, 128> live = {};
};

std::mutex s_probe_mutex;
allocation_probe *s_probe = nullptr;

void receive(int64_t, potr_peer_id, potr_event, const void *, size_t) {}

/* porter からの確保と解放を記録し、実関数へ委譲する。cplat の中の確保は追跡しない。
 * 失敗させるのは open を呼ぶスレッドの確保に限り、別のスレッドからの解放も照合する。 */
void *allocate_and_track(size_t size)
{
    std::lock_guard<std::mutex> lock(s_probe_mutex);
    const bool tracked = s_probe != nullptr && s_probe->owner == std::this_thread::get_id();
    if (tracked && size == s_probe->fail_size && ++s_probe->matching_calls == s_probe->fail_occurrence)
    {
        ++s_probe->failures;
        return nullptr;
    }

    void *ptr = delegate_real_cplat_malloc(size);
    if (tracked && ptr != nullptr)
    {
        ++s_probe->allocated;

        for (auto &slot : s_probe->live)
        {
            if (slot == nullptr)
            {
                slot = ptr;
                return ptr;
            }
        }

        s_probe->overflow = 1;
    }

    return ptr;
}

void free_and_track(void *ptr)
{
    std::lock_guard<std::mutex> lock(s_probe_mutex);

    if (s_probe != nullptr && ptr != nullptr)
    {
        for (auto &slot : s_probe->live)
        {
            if (slot == ptr)
            {
                slot = nullptr;
                ++s_probe->freed;
                break;
            }
        }
    }

    delegate_real_cplat_free(ptr);
}
} // namespace

struct allocation_case
{
    const char *name;
    size_t size;
    size_t occurrence;
};

void PrintTo(const allocation_case &, std::ostream *);
void PrintTo(const allocation_case &c, std::ostream *os)
{
    *os << "name: \"" << c.name << "\", size: " << c.size << ", occurrence: " << c.occurrence;
}

class porterSendRecvFaultTestTcpAllocationFailureTest : public TestWithParam<allocation_case>
{
  protected:
    NiceMock<Mock_cplat> mock_cplat;
    potr_global_config global = {};
    potr_service_def service = {};
    potr_context *handle = nullptr;
    allocation_probe probe;

    // [サブ手順 名前=porterSendRecvFaultTestTcpAllocationFailureTest.SetUp]
    void SetUp() override
    {
        uint16_t port = allocateTestPort(); // [状態] - 待ち受けに使うポートを allocateTestPort() で払い出す。
        ASSERT_NE(0U, port);                // [状態確認] - allocateTestPort() の戻り値が 0 以外であること。

        // プロセス共通トレーサーの寿命は service_close を超えるため、追跡開始前に初期化します。
        ASSERT_NE(nullptr, potr_tracer_get()); // [状態確認] - potr_tracer_get() の戻り値が nullptr 以外であること。

        // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
        // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
        ASSERT_TRUE(porter_test_start_error_trace());
        porter_test_init_global_time_settings(global);
        porter_test_init_service_time_settings(service);
        global.window_size = 16;
        global.max_payload = payload_size;
        global.max_message_size = message_size;
        global.send_queue_depth = 16;
        service.service_id = 7183;
        service.type = POTR_TYPE_TCP;
        service.dst_port = port;
        service.encrypt_enabled = 1;

        for (size_t i = 0; i < POTR_MAX_PATH; ++i)
        {
            cplat_strcpy(service.src_addr[i], sizeof(service.src_addr[i]), "127.0.0.1");
            cplat_strcpy(service.dst_addr[i], sizeof(service.dst_addr[i]), "127.0.0.1");
            service.dst_addr[i][8] = static_cast<char>('1' + i);
        }

        // [状態] - cplat_malloc() から、指定した確保だけ nullptr を返し、それ以外は実関数の結果を記録して返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_malloc(_)).WillByDefault(allocate_and_track);

        // [状態] - cplat_free() が、解放を記録して実関数を呼び出すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_free(_)).WillByDefault(free_and_track);
        std::lock_guard<std::mutex> lock(s_probe_mutex);
        s_probe = &probe;
    }
    // [サブ手順終了]

    void arm(size_t size, size_t occurrence)
    {
        std::lock_guard<std::mutex> lock(s_probe_mutex);
        probe.fail_size = size;
        probe.fail_occurrence = occurrence;
        probe.matching_calls = 0;
        probe.failures = 0;
    }

    allocation_probe snapshot()
    {
        std::lock_guard<std::mutex> lock(s_probe_mutex);
        return probe;
    }

    int open()
    {
        return potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U, receive, &handle,
                                 nullptr);
    }

    int close()
    {
        int ret = potr_service_close(handle);
        handle = nullptr;

        return ret;
    }

    // [サブ手順 名前=porterSendRecvFaultTestTcpAllocationFailureTest.TearDown]
    void TearDown() override
    {
        arm(0, 0);

        if (handle != nullptr)
        {
            close();
        }

        std::lock_guard<std::mutex> lock(s_probe_mutex);
        s_probe = nullptr;
    }
    // [サブ手順終了]
};

// 受信バッファーの確保失敗後に、確保済み領域と全経路の listen ソケットを解放することの確認
// [サブ手順参照 名前=porterSendRecvFaultTestTcpAllocationFailureTest.SetUp 回数=PARAM]
TEST_P(porterSendRecvFaultTestTcpAllocationFailureTest, releases_buffers_and_reopens_endpoints)
{
    // Arrange
    const auto target = GetParam();
    size_t expected_calls = 1U;

    if (target.size == recv_wire_size)
    {
        // 経路別受信バッファーと、経路別先読みバッファーです。
        expected_calls = 2 * POTR_MAX_PATH;
    }
    else if (target.size == compress_size)
    {
        // 組み立て用と受信用に加えて、同じサイズになるまとめ送りの平文バッファーです。
        expected_calls = 3U;
    }

    arm(target.size, 0); // [状態] - 全 4 経路の TCP 受信者で、対象サイズの確保回数を記録する。

    // Pre-Assert
    // Act
    int baseline_ret = open(); // [手順] - 注入せずに open() を呼び出す。
    auto baseline = snapshot();

    // Assert
    ASSERT_EQ(POTR_OK, baseline_ret); // [確認_正常系 回数=PARAM] - 注入前の open() の戻り値が POTR_OK であること。
    ASSERT_NE(nullptr, handle);       // [確認_正常系 回数=PARAM] - 注入前の handle が nullptr 以外であること。

    // [確認_正常系 回数=PARAM] - baseline.matching_calls が expected_calls と一致すること。(対象サイズの全バッファー確保を捕捉したことの確認)
    ASSERT_EQ(expected_calls, baseline.matching_calls);

    // Act_2
    int baseline_close_ret = close(); // [手順] - 注入前のサービスに対して close() を呼び出す。
    auto baseline_closed = snapshot();

    // Assert_2
    // [確認_正常系 回数=PARAM] - 注入前の close() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, baseline_close_ret);

    // [確認_正常系 回数=PARAM] - baseline_closed.overflow が 0U であること。(確保追跡の容量を超えないことの確認)
    ASSERT_EQ(0U, baseline_closed.overflow);

    // [確認_正常系 回数=PARAM] - baseline_closed.freed が baseline_closed.allocated と一致すること。(正常終了で追跡した全領域を解放したことの確認)
    ASSERT_EQ(baseline_closed.allocated, baseline_closed.freed);

    // Arrange_3
    arm(target.size, target.occurrence);

    // Pre-Assert_3
    // Act_3
    int failure_ret = open(); // [手順] - 指定受信バッファーの cplat_malloc() だけが失敗する状態で open() を呼び出す。
    auto failed = snapshot();
    arm(0, 0);

    // Assert_3
    // [確認_異常系 回数=PARAM] - failed.failures が 1U であること。(指定した確保で 1 回だけ失敗を注入したことの確認)
    EXPECT_EQ(1U, failed.failures);

    // [確認_異常系 回数=PARAM] - 注入時の open() の戻り値が POTR_ERR_OUT_OF_MEMORY であること。
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, failure_ret);
    EXPECT_EQ(nullptr, handle); // [確認_異常系 回数=PARAM] - 失敗時の handle が nullptr であること。

    // [確認_異常系 回数=PARAM] - failed.allocated が baseline_closed.allocated より大きいこと。(失敗より前に実際の確保が成功したことの確認)
    EXPECT_GT(failed.allocated, baseline_closed.allocated);

    // [確認_異常系 回数=PARAM] - failed.overflow が 0U であること。(失敗経路でも確保追跡の容量を超えないことの確認)
    EXPECT_EQ(0U, failed.overflow);

    // [確認_異常系 回数=PARAM] - failed.freed が failed.allocated と一致すること。(失敗時に確保済み領域をすべて解放したことの確認)
    EXPECT_EQ(failed.allocated, failed.freed);

    // Cleanup
    if (handle != nullptr)
    {
        close();
    }

    // Act_4
    int reopen_ret = open(); // [手順] - 注入を解除し、同じ 4 エンドポイントを指定して open() を呼び出す。

    // Assert_4
    // [確認_正常系 回数=PARAM] - 失敗後の open() の戻り値が POTR_OK であること。(全 listen ソケットを再利用できることの確認)
    ASSERT_EQ(POTR_OK, reopen_ret);
    ASSERT_NE(nullptr, handle); // [確認_正常系 回数=PARAM] - 再オープン後の handle が nullptr 以外であること。

    // Act_5
    int close_ret = close(); // [手順] - 再オープンしたサービスに対して close() を呼び出す。
    auto closed = snapshot();

    // Assert_5
    EXPECT_EQ(POTR_OK, close_ret); // [確認_正常系 回数=PARAM] - 再オープン後の close() の戻り値が POTR_OK であること。

    // [確認_正常系 回数=PARAM] - closed.overflow が 0U であること。(再オープン後も確保追跡の容量を超えないことの確認)
    EXPECT_EQ(0U, closed.overflow);

    // [確認_正常系 回数=PARAM] - closed.freed が closed.allocated と一致すること。(再オープン後も追跡した全領域を解放したことの確認)
    EXPECT_EQ(closed.allocated, closed.freed);
}
// [サブ手順参照 名前=porterSendRecvFaultTestTcpAllocationFailureTest.TearDown 回数=PARAM]

/* 圧縮用の領域は送信時に呼び出しごとに確保するため、open 時の max_message_size は組み立て用の次が受信用です。
 * 復号用、recv_buf、連結バッファーは固有のサイズです。経路別受信バッファーは、経路別先読みバッファーより先に確保します。
 * まとめ送りの平文バッファーは max_message_size と同じサイズの 3 番目です。
 * 総 malloc 回数には依存せず、公開設定から決まるサイズの出現順で指定します。 */
INSTANTIATE_TEST_SUITE_P(
    receive_buffers, porterSendRecvFaultTestTcpAllocationFailureTest,
    Values(allocation_case{"recv_buf", recv_wire_size + 1U, 1}, allocation_case{"recv_compress_buf", compress_size, 2},
           allocation_case{"recv_crypto_buf", recv_payload_size, 1},
           allocation_case{"tcp_recv_buf_0", recv_wire_size, 1}, allocation_case{"tcp_recv_buf_1", recv_wire_size, 2},
           allocation_case{"tcp_recv_buf_2", recv_wire_size, 3}, allocation_case{"tcp_recv_buf_3", recv_wire_size, 4},
           allocation_case{"send_batch_plain_buf", batch_plain_size, 3},
           allocation_case{"send_batch_wire_buf", batch_wire_size, 1}),
    [](const TestParamInfo<allocation_case> &param_info) { return param_info.param.name; });
