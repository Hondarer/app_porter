#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <mock_string.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <cplat/net/byteorder.h>
#include <algorithm>
#include <chrono>
#include <thread>
#include <cstring>
#include <deque>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

using namespace testing;

// UDP のまとめ送りの確認用 fixture。送信キューを模擬し、データグラムの送信を記録する。
// -Wpadded の警告を避けるため、メンバーは 8 [byte] 境界のものだけとし、ソケット値は静的定数とする。
class potrSendThreadUdpBatchTest : public Test
{
  protected:
    static constexpr cplat_socket first_sock = (cplat_socket)5;
    static constexpr cplat_socket second_sock = (cplat_socket)6;

    // [サブ手順 名前=potrSendThreadUdpBatchTest.SetUp]
    void SetUp() override
    {
        memset(&ctx, 0, sizeof(ctx));
        // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
        delegate_real_cplat_local_lock_create(&ctx.send_window_mutex);
        wire_buf.assign(POTR_PACKET_HEADER_SIZE + 1400U, 0U);
        sealed_buf.assign(POTR_PACKET_HEADER_SIZE + 1400U + POTR_CRYPTO_TAG_SIZE, 0U);
        batch_plain_buf.assign(POTR_SEND_BATCH_MAX_PACKETS * 1400U, 0U);
        batch_wire_buf.assign(POTR_SEND_BATCH_MAX_PACKETS * sealed_buf.size(), 0U);
        ctx.service.type = POTR_TYPE_UNICAST; // [状態] - 片方向の unicast とする。
        ctx.role = POTR_ROLE_SENDER;          // [状態] - 送信者とする。
        ctx.global.max_payload = 1400U;       // [状態] - 最大ペイロード長を設定する。
        ctx.crypto_buf = sealed_buf.data();
        ctx.crypto_buf_size = sealed_buf.size();
        ctx.send_wire_buf = wire_buf.data(); // [状態] - 送信 wire 組立バッファーを設定する。
        ctx.send_batch_plain_buf = batch_plain_buf.data();
        ctx.send_batch_wire_buf = batch_wire_buf.data();
        ctx.send_batch_cap = POTR_SEND_BATCH_MAX_PACKETS; // [状態] - まとめ送りの上限を 16 個とする。
        ctx.n_path = 1;                                   // [状態] - path 数を 1 とする。
        ctx.sock[0] = first_sock;                         // [状態] - path 0 のソケットを開いているものとする。
        cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELAXED);
        ON_CALL(mock_porter, potr_internal_window_send_push(_, _))
            .WillByDefault(
                [this](potr_internal_window *window, const potr_packet *)
                {
                    window->next_seq++;
                    confirm_sent(window);
                    return POTR_OK;
                }); // [状態] - DATA 保持時に送信通番を進め、送った時点で相手に届いたものとする。
        ON_CALL(mock_cplat, cplat_utc_time_now(_))
            .WillByDefault(Return(CPLAT_ERR_UNKNOWN)); // [状態] - 封緘結果を固定するため、実時刻の取得を失敗させる。
        ON_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
            .WillByDefault(
                [this](potr_internal_send_queue *, potr_internal_payload_elem *out, cplat_atomic_i32 *)
                {
                    return takeFront(out, POTR_ERR_CANCELED);
                }); // [状態] - 模擬キューの先頭を取り出し、空なら停止を返す。
        ON_CALL(mock_porter, potr_internal_send_queue_try_pop(&ctx.send_queue, _))
            .WillByDefault([this](potr_internal_send_queue *, potr_internal_payload_elem *out)
                           { return takeFront(out, POTR_ERR_EMPTY); }); // [状態] - 模擬キューの先頭を取り出す。
        ON_CALL(mock_porter, potr_internal_send_queue_peek(&ctx.send_queue, _))
            .WillByDefault([this](potr_internal_send_queue *, potr_internal_payload_elem *out)
                           { return peekFront(out, POTR_ERR_EMPTY); }); // [状態] - 模擬キューの先頭を参照する。
        ON_CALL(mock_porter, potr_internal_udp_sendto_multi(_, _, _, _, _))
            .WillByDefault(
                [this](potr_context *, int path_idx, const cplat_socket_datagram *datagrams, size_t count,
                       int *results_out)
                {
                    std::vector<std::vector<uint8_t>> call;
                    std::vector<int> results;
                    if (!multi_results.empty())
                    {
                        results = multi_results.front();
                        multi_results.pop_front();
                    }
                    for (size_t i = 0U; i < count; ++i)
                    {
                        const uint8_t *bytes = static_cast<const uint8_t *>(datagrams[i].buf);
                        call.emplace_back(bytes, bytes + datagrams[i].size);
                        multi_endpoints.push_back(datagrams[i].endpoint);
                        results_out[i] = (i < results.size()) ? results[i] : POTR_OK;
                    }
                    multi_paths.push_back(path_idx);
                    multi_calls.push_back(call);
                    return POTR_OK;
                }); // [状態] - 一括の送信を記録し、指定した結果 (既定は全件成功) を返す。
        ON_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
            .WillByDefault(
                [this](potr_context *, int path_idx, const void *buf, size_t size, const cplat_ipv4_endpoint *,
                       cplat_error *)
                {
                    const uint8_t *bytes = static_cast<const uint8_t *>(buf);
                    single_paths.push_back(path_idx);
                    single_bufs.push_back(buf);
                    single_calls.emplace_back(bytes, bytes + size);
                    return POTR_OK;
                }); // [状態] - 1 個の送信を記録して成功を返す。
    }
    // [サブ手順終了]

    /* 送信ウィンドウに置いた DATA が、送った時点で相手に届いたものとして記録する。 */
    void confirm_sent(const potr_internal_window *window)
    {
        if (window == &ctx.send_window)
        {
            ctx.delivery.confirmed_seq = window->next_seq;
        }
        for (potr_internal_peer_context &peer : peers)
        {
            if (window == &peer.send_window)
            {
                peer.delivery.confirmed_seq = window->next_seq;
            }
        }
    }

    // [サブ手順 名前=potrSendThreadUdpBatchTest.setupN1]
    // N:1 サーバーとし、ピア 5 とピア 6 を、それぞれの送信先とともに検索できるようにする。
    void setupN1()
    {
        ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1; // [状態] - N:1 サーバーとする。
        ctx.role = POTR_ROLE_RECEIVER;
        ctx.is_multi_peer = 1; // [状態] - N:1 モードとする。
        delegate_real_cplat_local_lock_create(&ctx.peers_mutex);
        for (size_t i = 0U; i < 2U; ++i)
        {
            peers[i] = {};
            peers[i].active = 1;
            peers[i].peer_id = static_cast<potr_peer_id>(5U + i);
            peers[i].dest_addr[0].address = 0x0100007FU;
            peers[i].dest_addr[0].port = cplat_hton16(static_cast<uint16_t>(9000U + i));
            delegate_real_cplat_local_lock_create(&peers[i].send_window_mutex);
        } // [状態] - ピア 5 とピア 6 を、送信先のポートを分けて用意する。
        ON_CALL(mock_porter, potr_internal_peer_find_by_id(&ctx, 5U))
            .WillByDefault(Return(&peers[0])); // [状態] - ピア 5 を検索できるようにする。
        ON_CALL(mock_porter, potr_internal_peer_find_by_id(&ctx, 6U))
            .WillByDefault(Return(&peers[1])); // [状態] - ピア 6 を検索できるようにする。
        n1_ready = 1;
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrSendThreadUdpBatchTest.TearDown]
    void TearDown() override
    {
        if (n1_ready != 0)
        {
            for (size_t i = 0U; i < 2U; ++i)
            {
                delegate_real_cplat_local_lock_dispose(peers[i].send_window_mutex);
            }
            delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
        }
        delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrSendThreadUdpBatchTest.addMessage]
    // size [byte] のメッセージを、送信 API と同じ規則で断片に分けて、peer_id 宛ての登録対象へ加える。
    void addMessage(size_t size, uint8_t seed, potr_peer_id peer_id = POTR_PEER_NA)
    {
        const size_t max_chunk = 1400U - POTR_PAYLOAD_ELEM_HDR_SIZE - tag_reserve;
        size_t offset = 0U;

        messages.emplace_back(size);
        std::vector<uint8_t> &data = messages.back();
        for (size_t i = 0U; i < size; ++i)
        {
            data[i] = static_cast<uint8_t>(seed + i);
        }
        while (offset < size)
        {
            potr_internal_payload_elem entry = {};
            const size_t chunk = (std::min)(max_chunk, size - offset);
            entry.peer_id = peer_id;
            entry.flags = (offset + chunk < size) ? POTR_FLAG_MORE_FRAG : 0U;
            if (offset != 0U)
            {
                entry.flags |= POTR_FLAG_CONTINUATION;
            }
            entry.payload_size = static_cast<uint16_t>(chunk);
            entry.payload = data.data() + offset;
            entries.push_back(entry);
            offset += chunk;
        }
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrSendThreadUdpBatchTest.runQueue]
    // 登録対象を模擬キューへ積み、送信スレッドを開始して、キューが空になって終了するまで待つ。
    int runQueue()
    {
        queue.assign(entries.begin(), entries.end());
        clearSends();
        int ret = potr_internal_send_thread_start(&ctx); // [手順] - send を開始する。
        potr_internal_send_thread_stop(&ctx);            // [手順] - send を停止して終了を待つ。
        return ret;
    }
    // [サブ手順終了]

    void clearSends()
    {
        multi_paths.clear();
        multi_calls.clear();
        multi_endpoints.clear();
        single_paths.clear();
        single_bufs.clear();
        single_calls.clear();
    }

    int takeFront(potr_internal_payload_elem *out, int empty_result)
    {
        if (queue.empty())
        {
            return empty_result;
        }
        *out = queue.front();
        queue.pop_front();
        return POTR_OK;
    }

    int peekFront(potr_internal_payload_elem *out, int empty_result)
    {
        if (queue.empty())
        {
            return empty_result;
        }
        *out = queue.front();
        return POTR_OK;
    }

    static potr_packet parseDatagram(const std::vector<uint8_t> &bytes)
    {
        potr_packet packet = {};
        EXPECT_EQ(POTR_OK, potr_internal_packet_parse(&packet, bytes.data(), bytes.size()));
        return packet;
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx;
    potr_internal_peer_context peers[2];
    size_t n1_ready = 0U;
    size_t tag_reserve = 0U; /* 断片の大きさから除く、認証タグの長さ [byte]。 */
    std::vector<uint8_t> wire_buf;
    std::vector<uint8_t> sealed_buf;
    std::vector<uint8_t> batch_plain_buf;
    std::vector<uint8_t> batch_wire_buf;
    std::deque<std::vector<uint8_t>> messages;
    std::vector<potr_internal_payload_elem> entries;
    std::deque<potr_internal_payload_elem> queue;
    std::deque<std::vector<int>> multi_results;
    std::vector<int> multi_paths;
    std::vector<std::vector<std::vector<uint8_t>>> multi_calls;
    std::vector<const cplat_ipv4_endpoint *> multi_endpoints;
    std::vector<int> single_paths;
    std::vector<const void *> single_bufs;
    std::vector<std::vector<uint8_t>> single_calls;
};

// 5000 [byte] のメッセージの 4 個の断片を、連番の 4 個のデータグラムとして 1 回で送り、送信ウィンドウに 4 個登録することの確認
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
TEST_F(potrSendThreadUdpBatchTest, udp_fragmented_message_sent_in_one_call)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage]
    addMessage(5000U, 0x10U); // [状態] - 4 個の断片に分かれる 5000 [byte] のメッセージを登録する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_udp_sendto() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - potr_internal_window_send_push() が 4 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_window_send_push(&ctx.send_window, _)).Times(4);
    // [Pre-Assert確認_正常系] - 取り出した 4 件を成功として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue)).Times(4);

    // Act
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    int actual_ret = runQueue();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);       // [確認_正常系] - 開始に成功すること。
    ASSERT_EQ(1U, multi_calls.size());    // [確認_正常系] - 一括の送信を 1 回呼び出すこと。
    EXPECT_EQ(0, multi_paths[0]);         // [確認_正常系] - path 0 へ送ること。
    ASSERT_EQ(4U, multi_calls[0].size()); // [確認_正常系] - 4 個のデータグラムを送ること。
    for (size_t i = 0U; i < 4U; ++i)
    {
        potr_packet packet = parseDatagram(multi_calls[0][i]);
        // [確認_正常系 回数=4] - i 番目のデータグラムの通番が i であること。
        EXPECT_EQ(static_cast<uint32_t>(i), packet.seq_num);
        // [確認_正常系 回数=4] - i 番目のデータグラムの送信先が path 0 の送信先であること。
        EXPECT_EQ(&ctx.dest_addr[0], multi_endpoints[i]);
    }
    EXPECT_EQ(4U, ctx.send_window.next_seq); // [確認_正常系] - 4 個の DATA の通番を消費すること。
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

// キューにある複数のメッセージを、メッセージの境界をまたいで 1 回の一括の送信にまとめることの確認
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
TEST_F(potrSendThreadUdpBatchTest, udp_messages_across_boundaries_sent_in_one_call)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage 回数=3]
    addMessage(8U, 0x20U);    // [状態] - 分割されないメッセージを登録する。
    addMessage(2000U, 0x30U); // [状態] - 2 個の断片に分かれるメッセージを登録する。
    addMessage(8U, 0x40U);    // [状態] - 分割されないメッセージを登録する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 取り出した 4 件を成功として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue)).Times(4);

    // Act
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    int actual_ret = runQueue();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);          // [確認_正常系] - 開始に成功すること。
    ASSERT_EQ(1U, multi_calls.size());       // [確認_正常系] - 一括の送信を 1 回呼び出すこと。
    EXPECT_EQ(3U, multi_calls[0].size());    // [確認_正常系] - 外側パケット 3 個を 1 回で送ること。
    EXPECT_EQ(0U, single_calls.size());      // [確認_正常系] - 1 個の送信を呼び出さないこと。
    EXPECT_EQ(3U, ctx.send_window.next_seq); // [確認_正常系] - 3 個の DATA の通番を消費すること。
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

// 複数のメッセージを、パッキング待ちの有無によらず、自局の上限まで詰めることの確認
// potr-req: id=POTR-MESSAGE-FUNC-012; uuid=5d6763fb-df42-4e43-8ff3-bba3095805a1
TEST_F(potrSendThreadUdpBatchTest, udp_messages_are_packed_up_to_own_limit)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage 回数=3]
    // [状態] - エレメントが 50 バイトになるメッセージを 3 件登録する。
    addMessage(44U, 0x20U);
    addMessage(44U, 0x30U);
    addMessage(44U, 0x40U);
    // [状態] - max_payload が 1,400、MTU から求めた上限が 100 の送信者とする。
    cplat_atomic_store_u32(&ctx.mtu_payload_limit, 100U, CPLAT_MEMORY_ORDER_RELEASE);
    // [状態] - 待ち時間つきの参照でも、模擬キューの先頭を参照する。空の場合は時間切れとする。
    ON_CALL(mock_porter, potr_internal_send_queue_peek_timed(&ctx.send_queue, _, _))
        .WillByDefault([this](potr_internal_send_queue *, potr_internal_payload_elem *out, cplat_timespan)
                       { return peekFront(out, POTR_ERR_TIMEOUT); });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    const int actual_ret = runQueue();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);       // [確認_正常系] - 開始に成功すること。
    ASSERT_EQ(1U, multi_calls.size());    // [確認_正常系] - 一括の送信を 1 回呼び出すこと。
    ASSERT_EQ(2U, multi_calls[0].size()); // [確認_正常系] - 外側パケットが 2 個であること。
    // [確認_正常系] - 1 個目に、上限ちょうどの 2 件を詰めること。
    EXPECT_EQ(POTR_PACKET_HEADER_SIZE + 100U, multi_calls[0][0].size());
    EXPECT_EQ(POTR_PACKET_HEADER_SIZE + 50U,
              multi_calls[0][1].size()); // [確認_正常系] - 2 個目に、残りの 1 件を入れること。

    // Act_2
    ctx.service.pack_wait.control = POTR_TIME_CONTROL_VALUE;
    ctx.service.pack_wait.value = cplat_timespan{1, 0}; // [状態] - パッキング待ちを 1 秒とする。
    // [状態] - 待つ前に期限が過ぎないよう、cplat_monotonic_time_now() から、出力引数に 1 秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            });
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    const int actual_ret_2 = runQueue();

    // Assert_2
    EXPECT_EQ(POTR_OK, actual_ret_2);   // [確認_正常系] - 開始に成功すること。
    ASSERT_EQ(2U, single_calls.size()); // [確認_正常系] - 外側パケット 2 個を、1 個ずつ送ること。
    // [確認_正常系] - 1 個目に、上限ちょうどの 2 件を詰めること。
    EXPECT_EQ(POTR_PACKET_HEADER_SIZE + 100U, single_calls[0].size());
    EXPECT_EQ(POTR_PACKET_HEADER_SIZE + 50U,
              single_calls[1].size()); // [確認_正常系] - 2 個目に、残りの 1 件を入れること。
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

// 上限 (16 個) を超える分は、次の一括の送信に分かれることの確認
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
TEST_F(potrSendThreadUdpBatchTest, udp_packets_over_cap_split_into_next_call)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage]
    addMessage(20U * (1400U - POTR_PAYLOAD_ELEM_HDR_SIZE),
               0x50U); // [状態] - 20 個の断片に分かれるメッセージを登録する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 取り出した 20 件を成功として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue)).Times(20);

    // Act
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    int actual_ret = runQueue();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);                           // [確認_正常系] - 開始に成功すること。
    ASSERT_EQ(2U, multi_calls.size());                        // [確認_正常系] - 2 回の一括の送信に分かれること。
    EXPECT_EQ(16U, multi_calls[0].size());                    // [確認_正常系] - 1 回目は上限の 16 個であること。
    EXPECT_EQ(4U, multi_calls[1].size());                     // [確認_正常系] - 2 回目は残りの 4 個であること。
    EXPECT_EQ(16U, parseDatagram(multi_calls[1][0]).seq_num); // [確認_正常系] - 2 回目は通番 16 から続くこと。
    EXPECT_EQ(20U, ctx.send_window.next_seq);                 // [確認_正常系] - 20 個の DATA の通番を消費すること。
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

namespace
{

/** 受信者の管理表を使う種別です。 */
struct AllowanceParam
{
    const char *name;
    potr_type type;
    int _pad; /**< パディング。 */
};

void PrintTo(const AllowanceParam &, std::ostream *);
void PrintTo(const AllowanceParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type);
}

} // namespace

class potrSendThreadAllowanceTest : public potrSendThreadUdpBatchTest, public WithParamInterface<AllowanceParam>
{
};

// 3 つの片方向の種別で、範囲までに送出できる数 (3 個) が上限 (16 個) より少ない場合に、一括の送信をその数で区切ることの確認 (AC-01)
// potr-req: id=POTR-DELIVERY-FUNC-018; uuid=7ec73e14-fe88-4e9c-994a-6d8990caa4ba
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp 回数=PARAM]
TEST_P(potrSendThreadAllowanceTest, udp_batch_is_limited_by_send_limit_allowance)
{
    // Arrange
    ctx.service.type = GetParam().type; // [状態] - 通信種別を param.type とする。
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage 回数=PARAM]
    addMessage(8U * (1400U - POTR_PAYLOAD_ELEM_HDR_SIZE), 0x58U); // [状態] - 8 個の断片に分かれるメッセージを登録する。
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD | 3U, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.flow_request_pending, 1, CPLAT_MEMORY_ORDER_RELAXED);
    // [状態] - 相手から範囲を受けている状態にし、送信スレッドが抑制の判定を行うようにする。
    // [状態] - 抑制せず、範囲までに送出できる数を 3 個として返す。
    ON_CALL(mock_porter, potr_internal_flow_control_suppressed(&ctx, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(3U), Return(0)));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 取り出した 8 件を成功として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue)).Times(8);

    // Act
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue 回数=PARAM]
    int actual_ret = runQueue();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);          // [確認_正常系 回数=PARAM] - 開始に成功すること。
    ASSERT_EQ(3U, multi_calls.size());       // [確認_正常系 回数=PARAM] - 3 回の一括の送信に分かれること。
    EXPECT_EQ(3U, multi_calls[0].size());    // [確認_正常系 回数=PARAM] - 1 回目は送出できる数の 3 個であること。
    EXPECT_EQ(3U, multi_calls[1].size());    // [確認_正常系 回数=PARAM] - 2 回目も 3 個であること。
    EXPECT_EQ(2U, multi_calls[2].size());    // [確認_正常系 回数=PARAM] - 3 回目は残りの 2 個であること。
    EXPECT_EQ(8U, ctx.send_window.next_seq); // [確認_正常系 回数=PARAM] - 8 個の DATA の通番を消費すること。
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(Types, potrSendThreadAllowanceTest,
                         Values(AllowanceParam{"unicast", POTR_TYPE_UNICAST, 0},
                                AllowanceParam{"multicast", POTR_TYPE_MULTICAST, 0},
                                AllowanceParam{"broadcast", POTR_TYPE_BROADCAST, 0}),
                         [](const TestParamInfo<AllowanceParam> &param_info)
                         { return std::string(param_info.param.name); });

// 暗号化で、各データグラムを個別に封緘し、受信側の開封で元の外側パケットに戻ることの確認
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
TEST_F(potrSendThreadUdpBatchTest, udp_encrypted_batch_seals_each_packet)
{
    // Arrange
    std::vector<std::vector<uint8_t>> plain;
    std::vector<uint8_t> opened(1400U, 0U);
    tag_reserve = POTR_CRYPTO_TAG_SIZE;
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage]
    addMessage(5000U, 0x60U); // [状態] - 暗号化ありの大きさで、4 個の断片に分かれるメッセージを登録する。
    // [状態] - 暗号化しない場合も同じ大きさのパケットになるよう、自局の上限を認証タグの長さだけ小さくする。
    cplat_atomic_store_u32(&ctx.mtu_payload_limit, 1400U - POTR_CRYPTO_TAG_SIZE, CPLAT_MEMORY_ORDER_RELAXED);
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    (void)runQueue();                  // [状態] - 暗号化しない場合のデータグラムを、元の外側パケットとして記録する。
    ASSERT_EQ(1U, multi_calls.size()); // [状態確認] - 暗号化しない場合も 1 回で送ること。
    for (const std::vector<uint8_t> &d : multi_calls[0])
    {
        potr_packet packet = parseDatagram(d);
        plain.emplace_back(packet.payload, packet.payload + packet.payload_size);
    }
    ctx.send_window.next_seq = 0U;
    ctx.tx_session.next_counter_hi = 0U;
    ctx.tx_session.next_counter_lo = 0U;
    ctx.service.encrypt_enabled = 1; // [状態] - パケットを暗号化する。
    cplat_atomic_store_u32(&ctx.mtu_payload_limit, 0U,
                           CPLAT_MEMORY_ORDER_RELAXED); // [状態] - 自局の上限を 1,400 に戻す。
    for (size_t i = 0U; i < sizeof(ctx.service.encrypt_key); ++i)
    {
        ctx.service.encrypt_key[i] = static_cast<uint8_t>(0xA0U + i);
    } // [状態] - 事前共有鍵を設定する。

    // Act
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    int actual_ret = runQueue();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);       // [確認_正常系] - 開始に成功すること。
    ASSERT_EQ(1U, multi_calls.size());    // [確認_正常系] - 一括の送信を 1 回呼び出すこと。
    ASSERT_EQ(4U, multi_calls[0].size()); // [確認_正常系] - 4 個のデータグラムを送ること。
    ASSERT_EQ(4U, plain.size());          // [確認_正常系] - 元の外側パケットが 4 個あること。
    for (size_t i = 0U; i < 4U; ++i)
    {
        potr_packet packet = parseDatagram(multi_calls[0][i]);
        uint8_t derived_key[POTR_CRYPTO_KEY_SIZE] = {};
        const potr_internal_u128 full_counter = {packet.tx_counter_high, packet.tx_counter};
        const potr_internal_u128 gen = potr_internal_u128_key_generation(full_counter);
        // [確認_正常系 回数=4] - i 番目のデータグラムを送出通番 i で個別に封緘すること。
        EXPECT_EQ(static_cast<uint64_t>(i), packet.tx_counter);
        // [状態確認] - PSK セッション世代鍵を導出できること。(確認 4 回)
        ASSERT_EQ(POTR_OK,
                  potr_internal_psk_derive_session_key(ctx.service.encrypt_key, packet.service_id, packet.member_id,
                                                       packet.session_tv_sec, packet.session_tv_nsec, packet.session_id,
                                                       POTR_INTERNAL_PSK_DEST_UNICAST, 0U, gen, derived_key));
        // [確認_正常系 回数=4] - i 番目のデータグラムを導出した世代鍵で開封できること。
        EXPECT_EQ(POTR_OK, potr_internal_packet_open(&packet, multi_calls[0][i].data(), derived_key, opened.data(),
                                                     opened.size()));
        // [確認_正常系 回数=4] - 開封した i 番目の外側パケットの通番が i であること。
        EXPECT_EQ(static_cast<uint32_t>(i), packet.seq_num);
        // [確認_正常系 回数=4] - 開封した i 番目のペイロードが元の外側パケットと一致すること。
        EXPECT_EQ(plain[i], std::vector<uint8_t>(packet.payload, packet.payload + packet.payload_size));
    }
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

// 2 経路で、経路ごとに 1 回ずつ、同じ通番の 4 個を送ることの確認
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
TEST_F(potrSendThreadUdpBatchTest, udp_two_paths_send_same_packets_per_path)
{
    // Arrange
    ctx.n_path = 2;            // [状態] - path 数を 2 とする。
    ctx.sock[1] = second_sock; // [状態] - path 1 のソケットを開いているものとする。
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage]
    addMessage(5000U, 0x70U); // [状態] - 4 個の断片に分かれるメッセージを登録する。

    // Act
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    int actual_ret = runQueue();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);       // [確認_正常系] - 開始に成功すること。
    ASSERT_EQ(2U, multi_calls.size());    // [確認_正常系] - 経路ごとに 1 回ずつ一括の送信を呼び出すこと。
    EXPECT_EQ(0, multi_paths[0]);         // [確認_正常系] - 1 回目は path 0 へ送ること。
    EXPECT_EQ(1, multi_paths[1]);         // [確認_正常系] - 2 回目は path 1 へ送ること。
    ASSERT_EQ(4U, multi_calls[0].size()); // [確認_正常系] - path 0 へ 4 個を送ること。
    ASSERT_EQ(4U, multi_calls[1].size()); // [確認_正常系] - path 1 へ 4 個を送ること。
    for (size_t i = 0U; i < 4U; ++i)
    {
        potr_packet first_path = parseDatagram(multi_calls[0][i]);
        potr_packet second_path = parseDatagram(multi_calls[1][i]);
        // [確認_正常系 回数=4] - 両経路の i 番目のデータグラムの通番が一致すること。
        EXPECT_EQ(first_path.seq_num, second_path.seq_num);
        // [確認_正常系 回数=4] - path 1 の i 番目のデータグラムの送信先が path 1 の送信先であること。
        EXPECT_EQ(&ctx.dest_addr[1], multi_endpoints[4U + i]);
    }
    EXPECT_EQ(4U, ctx.send_window.next_seq); // [確認_正常系] - 4 個の DATA の通番を 1 回だけ消費すること。
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

// 一部のデータグラムの送信が失敗しても、4 個すべてを送信ウィンドウに登録し、エントリを成功として完了させることの確認
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
TEST_F(potrSendThreadUdpBatchTest, udp_partial_failure_registers_all_packets)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage]
    addMessage(5000U, 0x78U); // [状態] - 4 個の断片に分かれるメッセージを登録する。
    // [状態] - 一括の送信で、2 個目と 4 個目の送信が失敗したことを返す。
    multi_results.push_back({POTR_OK, POTR_ERR_IO, POTR_OK, POTR_ERR_TIMEOUT});

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_window_send_push() が 4 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_window_send_push(&ctx.send_window, _)).Times(4);
    // [Pre-Assert確認_正常系] - 取り出した 4 件を成功として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue)).Times(4);
    // [Pre-Assert確認_正常系] - 送信失敗として完了させないこと。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete_failed(_, _)).Times(0);

    // Act
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    int actual_ret = runQueue();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);          // [確認_正常系] - 開始に成功すること。
    EXPECT_EQ(1U, multi_calls.size());       // [確認_正常系] - 一括の送信を 1 回呼び出すこと。
    EXPECT_EQ(4U, ctx.send_window.next_seq); // [確認_正常系] - 4 個の DATA の通番を消費すること。
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

// 一括の送信で送れなかったデータグラムを、送れたデータグラムと区別して、データグラムごとに 1 件ずつ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-027; uuid=b933c26b-5a5a-4aae-8d8e-a63e417c14d3
TEST_F(potrSendThreadUdpBatchTest, udp_partial_failure_is_recorded_per_datagram)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage]
    addMessage(5000U, 0x78U); // [状態] - 4 個の断片に分かれるメッセージを登録する。
    multi_results.push_back({POTR_OK, POTR_ERR_IO, POTR_OK, POTR_ERR_TIMEOUT});
    // [状態] - 一括の送信で、2 個目と 4 個目の送信が失敗したことを返す。
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx); // [状態] - 通信記録を使う。
    std::vector<int> results;
    std::vector<uint32_t> sequences;
    std::vector<size_t> sizes;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_trace_point_record_send() が、path 0、再送ではない送出として 4 回呼び出されること。
    // [Pre-Assert手順] - 送出の結果、通番、長さを記録する。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_send(&ctx, 0, _, _, _, _, _, 0))
        .Times(4)
        .WillRepeatedly(
            [&](potr_context *, int, const potr_packet *, const uint8_t *wire, size_t wire_size,
                const cplat_ipv4_endpoint *, int send_result, int)
            {
                results.push_back(send_result);
                sequences.push_back(parseDatagram(std::vector<uint8_t>(wire, wire + wire_size)).seq_num);
                sizes.push_back(wire_size);
            });

    // Act
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    int actual_ret = runQueue();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 開始に成功すること。
    // [確認_正常系] - 送れなかった 2 個目と 4 個目だけを、失敗として記録すること。
    EXPECT_EQ((std::vector<int>{POTR_OK, POTR_ERR_IO, POTR_OK, POTR_ERR_TIMEOUT}), results);
    EXPECT_EQ((std::vector<uint32_t>{0U, 1U, 2U, 3U}), sequences); // [確認_正常系] - 送る順に記録すること。
    ASSERT_EQ(1U, multi_calls.size());                             // [確認_正常系] - 一括の送信を 1 回呼び出すこと。
    for (size_t i = 0U; i < sizes.size(); i++)
    {
        SCOPED_TRACE(i);
        EXPECT_EQ(multi_calls[0][i].size(), sizes[i]); // [確認_正常系] - 送った長さを記録すること。(確認 4 回)
    }
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

// 最初の経路の封緘に失敗した場合、何も送らず、送信ウィンドウに登録せず、通番を進めないことの確認
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
TEST_F(potrSendThreadUdpBatchTest, udp_seal_failure_on_first_path_sends_nothing)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage]
    addMessage(5000U, 0x80U); // [状態] - 4 個の断片に分かれるメッセージを登録する。
    // [状態] - 3 個目の封緘で送出通番が尽きるようにする。
    ctx.tx_session.next_counter_hi = UINT64_MAX;
    ctx.tx_session.next_counter_lo = UINT64_MAX - 2U;

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 封緘できたパケットも含めて一括の送信を呼び出さないこと。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto_multi(_, _, _, _, _)).Times(0);
    // [Pre-Assert確認_異常系] - 1 個の送信も呼び出さないこと。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _)).Times(0);
    // [Pre-Assert確認_異常系] - 送信ウィンドウへ登録しないこと。
    EXPECT_CALL(mock_porter, potr_internal_window_send_push(_, _)).Times(0);
    // [Pre-Assert確認_異常系] - 取り出した 4 件を POTR_ERR_DISCONNECTED の送信失敗として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete_failed(&ctx.send_queue, POTR_ERR_DISCONNECTED)).Times(4);

    // Act
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    int actual_ret = runQueue();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);          // [確認_正常系] - 開始に成功すること。
    EXPECT_EQ(0U, ctx.send_window.next_seq); // [確認_異常系] - 送れなかった DATA の通番を消費しないこと。
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

// unicast_bidir で、送出上限を先頭のパケットにだけ載せ、先頭を送れた場合に限り記録することの確認
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
TEST_F(potrSendThreadUdpBatchTest, udp_piggyback_on_first_packet_only)
{
    // Arrange
    int flow_token = 0;
    std::vector<std::vector<std::vector<uint8_t>>> sent_calls;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR; // [状態] - unicast_bidir とする。
    ctx.flow_control = reinterpret_cast<struct potr_internal_flow_control *>(&flow_token);
    // [状態] - フロー制御を有効にし、相乗り対象の構成にする。
    ON_CALL(mock_porter, potr_internal_flow_control_piggyback_limit(&ctx, POTR_PEER_NA, _))
        .WillByDefault(DoAll(SetArgPointee<2>(123U), Return(1))); // [状態] - 相乗りする送出上限として 123 を返す。
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage]
    addMessage(5000U, 0x88U); // [状態] - 4 個の断片に分かれるメッセージを登録する。
    // [状態] - 1 回目の一括の送信は全件成功とする。
    multi_results.push_back({POTR_OK, POTR_OK, POTR_OK, POTR_OK});

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 相乗りの値を、一括の送信ごとに 1 回ずつ、2 回求めること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_piggyback_limit(&ctx, POTR_PEER_NA, _)).Times(2);
    // [Pre-Assert確認_正常系] - 先頭を送れた 1 回目に、相乗りを記録済みにすること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_piggyback_complete(&ctx, POTR_PEER_NA, 123U, 1)).Times(1);
    // [Pre-Assert確認_正常系] - 先頭を送れなかった 2 回目に、相乗りを記録しないこと。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_piggyback_complete(&ctx, POTR_PEER_NA, 123U, 0)).Times(1);

    // Act
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    int first_ret = runQueue();
    sent_calls = multi_calls;
    multi_results.push_back({POTR_ERR_IO, POTR_OK, POTR_OK, POTR_OK});
    // [手順] - 2 回目の一括の送信は先頭だけ失敗とする。
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    int second_ret = runQueue();

    // Assert
    EXPECT_EQ(POTR_OK, first_ret);       // [確認_正常系] - 1 回目の開始に成功すること。
    EXPECT_EQ(POTR_OK, second_ret);      // [確認_正常系] - 2 回目の開始に成功すること。
    ASSERT_EQ(1U, sent_calls.size());    // [確認_正常系] - 1 回目に一括の送信を 1 回呼び出すこと。
    ASSERT_EQ(4U, sent_calls[0].size()); // [確認_正常系] - 1 回目に 4 個のデータグラムを送ること。
    potr_packet head = parseDatagram(sent_calls[0][0]);
    // [確認_正常系] - 先頭のデータグラムに DATA フラグと POTR_FLAG_SEND_LIMIT の両方が立つこと。
    EXPECT_EQ((uint16_t)(POTR_FLAG_DATA | POTR_FLAG_SEND_LIMIT), head.flags);
    EXPECT_EQ(123U, head.ack_num); // [確認_正常系] - 先頭のデータグラムの ack_num に送出上限 123 が載ること。
    for (size_t i = 1U; i < 4U; ++i)
    {
        potr_packet rest = parseDatagram(sent_calls[0][i]);
        // [確認_正常系 回数=3] - 2 個目以降のデータグラムに POTR_FLAG_SEND_LIMIT が立たないこと。
        EXPECT_EQ((uint16_t)POTR_FLAG_DATA, rest.flags);
    }
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

// 1 個の外側パケットの場合と、パッキングの待ちがある場合に、従来の 1 個の送信 (crypto_buf への封緘) で送ることの確認
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
TEST_F(potrSendThreadUdpBatchTest, udp_single_packet_uses_single_packet_path)
{
    // Arrange
    std::vector<const void *> first_bufs;
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage]
    addMessage(8U, 0x90U); // [状態] - 分割されないメッセージを 1 件登録する。
    ON_CALL(mock_porter, potr_internal_send_queue_peek_timed(&ctx.send_queue, _, _))
        .WillByDefault(Return(POTR_ERR_TIMEOUT)); // [状態] - パッキングの待ちでは、追加のエントリはないものとする。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 一括の送信を呼び出さないこと。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto_multi(_, _, _, _, _)).Times(0);

    // Act
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    int no_wait_ret = runQueue();
    first_bufs = single_bufs;
    ctx.service.pack_wait = potr_time_setting{cplat_timespan{0, 10000000}, POTR_TIME_CONTROL_VALUE, 0U};
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    int wait_ret = runQueue();

    // Assert
    EXPECT_EQ(POTR_OK, no_wait_ret);  // [確認_正常系] - 待ちなしの開始に成功すること。
    EXPECT_EQ(POTR_OK, wait_ret);     // [確認_正常系] - 待ちありの開始に成功すること。
    ASSERT_EQ(1U, first_bufs.size()); // [確認_正常系] - 待ちなしで 1 個の送信を 1 回呼び出すこと。
    // [確認_正常系] - 待ちなしで crypto_buf から送ること。
    EXPECT_EQ(static_cast<const void *>(ctx.crypto_buf), first_bufs[0]);
    ASSERT_EQ(1U, single_bufs.size()); // [確認_正常系] - 待ちありで 1 個の送信を 1 回呼び出すこと。
    // [確認_正常系] - 待ちありで crypto_buf から送ること。
    EXPECT_EQ(static_cast<const void *>(ctx.crypto_buf), single_bufs[0]);
    EXPECT_EQ(2U, ctx.send_window.next_seq); // [確認_正常系] - 2 回の実行で 2 個の DATA の通番を消費すること。
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

// パッキングの待ちの時刻を取得できない場合に、取り出したメッセージを成功ではなく失敗として完了することの確認
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
TEST_F(potrSendThreadUdpBatchTest, pack_wait_clock_failure_completes_entry_as_failed)
{
    // Arrange
    int clock_calls = 0;
    int failing_call = 1;
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage]
    addMessage(8U, 0x90U); // [状態] - 分割されないメッセージを 1 件登録する。
    ctx.service.pack_wait = potr_time_setting{cplat_timespan{0, 10000000}, POTR_TIME_CONTROL_VALUE,
                                              0U}; // [状態] - パッキングの待ちを 10 [ms] にする。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return (++clock_calls >= failing_call) ? CPLAT_ERR_UNKNOWN : CPLAT_OK;
            }); // [状態] - 時刻の取得を、failing_call 回目から失敗させる。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 取り出したメッセージを、成功として完了しないこと。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(_)).Times(0);
    // [Pre-Assert確認_異常系] - 取り出したメッセージを、2 回の実行のそれぞれで POTR_ERR_IO の失敗として完了すること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete_failed(&ctx.send_queue, POTR_ERR_IO)).Times(2);

    // Act
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    int deadline_ret = runQueue(); // [手順] - 待ちの期限を求める時刻の取得を失敗させて、送信スレッドを実行する。
    cplat_atomic_store_i32(&ctx.fatal_error, POTR_OK, CPLAT_MEMORY_ORDER_RELAXED);
    clock_calls = 0;
    failing_call = 2;
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    int remaining_ret = runQueue(); // [手順] - 残り時間を求める時刻の取得を失敗させて、送信スレッドを実行する。

    // Assert
    EXPECT_EQ(POTR_OK, deadline_ret);  // [確認_正常系] - 1 回目の送信スレッドの開始に成功すること。
    EXPECT_EQ(POTR_OK, remaining_ret); // [確認_正常系] - 2 回目の送信スレッドの開始に成功すること。
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

// N:1 で、同じピア宛ての断片が 1 回の一括の送信にまとまり、別のピア宛てのエントリで区切られることの確認
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
TEST_F(potrSendThreadUdpBatchTest, n1_same_peer_entries_batched_and_other_peer_ends_batch)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.setupN1]
    setupN1();
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage 回数=3]
    addMessage(5000U, 0xA0U, 5U); // [状態] - ピア 5 宛てに、4 個の断片に分かれるメッセージを登録する。
    addMessage(2000U, 0xB0U, 6U); // [状態] - ピア 6 宛てに、2 個の断片に分かれるメッセージを登録する。
    addMessage(8U, 0xC0U, 5U);    // [状態] - ピア 5 宛てに、分割されないメッセージを登録する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 取り出した 7 件を完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue)).Times(7);

    // Act
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    int actual_ret = runQueue();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);       // [確認_正常系] - 開始に成功すること。
    ASSERT_EQ(2U, multi_calls.size());    // [確認_正常系] - 一括の送信を 2 回呼び出すこと。
    ASSERT_EQ(4U, multi_calls[0].size()); // [確認_正常系] - 1 回目はピア 5 宛ての 4 個であること。
    ASSERT_EQ(2U, multi_calls[1].size()); // [確認_正常系] - 2 回目はピア 6 宛ての 2 個であること。
    for (size_t i = 0U; i < 4U; ++i)
    {
        // [確認_正常系 回数=4] - 1 回目の i 番目のデータグラムの送信先がピア 5 であること。
        EXPECT_EQ(&peers[0].dest_addr[0], multi_endpoints[i]);
    }
    for (size_t i = 0U; i < 2U; ++i)
    {
        // [確認_正常系 回数=2] - 2 回目の i 番目のデータグラムの送信先がピア 6 であること。
        EXPECT_EQ(&peers[1].dest_addr[0], multi_endpoints[4U + i]);
    }
    ASSERT_EQ(1U, single_calls.size());           // [確認_正常系] - ピア 5 宛ての最後の 1 個は、1 個の送信で送ること。
    EXPECT_EQ(5U, peers[0].send_window.next_seq); // [確認_正常系] - ピア 5 の通番を 5 個消費すること。
    EXPECT_EQ(2U, peers[1].send_window.next_seq); // [確認_正常系] - ピア 6 の通番を 2 個消費すること。
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

// N:1 で、ピアの送出上限までに送出できる数 (3 個) を超えてまとめないことの確認
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
TEST_F(potrSendThreadUdpBatchTest, n1_batch_is_limited_by_peer_allowance)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.setupN1]
    setupN1();
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage]
    addMessage(8U * (1400U - POTR_PAYLOAD_ELEM_HDR_SIZE), 0xD0U,
               5U); // [状態] - ピア 5 宛てに、8 個の断片に分かれるメッセージを登録する。
    cplat_atomic_store_i32(&ctx.flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELAXED);
    // [状態] - 抑制の要求または送出上限を保持しているピアが 1 つあるものとする。
    // [状態] - ピア 5 を抑制せず、送出上限までに送出できる数を 3 個として返す。
    ON_CALL(mock_porter, potr_internal_flow_control_peer_state(&ctx, 5U, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<4>(3U), Return(0)));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 一括の送信ごとに、送出できる数の格納先を指定してピア 5 の状態を 3 回判定すること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_peer_state(&ctx, 5U, _, _, NotNull())).Times(3);
    // [Pre-Assert確認_正常系] - 取り出した 8 件を完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue)).Times(8);

    // Act
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    int actual_ret = runQueue();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);               // [確認_正常系] - 開始に成功すること。
    ASSERT_EQ(3U, multi_calls.size());            // [確認_正常系] - 3 回の一括の送信に分かれること。
    EXPECT_EQ(3U, multi_calls[0].size());         // [確認_正常系] - 1 回目は送出できる数の 3 個であること。
    EXPECT_EQ(3U, multi_calls[1].size());         // [確認_正常系] - 2 回目も 3 個であること。
    EXPECT_EQ(2U, multi_calls[2].size());         // [確認_正常系] - 3 回目は残りの 2 個であること。
    EXPECT_EQ(8U, peers[0].send_window.next_seq); // [確認_正常系] - ピア 5 の通番を 8 個消費すること。
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

// GROUP で、登録後に相手宛ての未送信の DATA を捨てた場合に、捨てる前の DATA を送らず、後の DATA だけを送ることの確認
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
TEST_F(potrSendThreadUdpBatchTest, group_drops_entries_registered_before_drop)
{
    // Arrange
    setupN1();                                      // [サブ手順参照 名前=potrSendThreadUdpBatchTest.setupN1]
    ctx.service.type = POTR_TYPE_UNICAST_RAW_GROUP; // [状態] - 通信種別を unicast_raw_group にする。
    peers[0].send_drop_epoch = 3U;                  // [状態] - ピア 5 の破棄の世代を 3 にする。
    addMessage(8U, 0xA0U, 5U);                      // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage]
    addMessage(8U, 0xB0U, 5U);                      // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage]
    entries[0].peer_drop_epoch = 2U;                // [状態] - 1 件目を、世代 2 のときに登録した DATA にする。
    entries[1].peer_drop_epoch = 3U;                // [状態] - 2 件目を、世代 3 のときに登録した DATA にする。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 送らない 1 件を、POTR_ERR_DISCONNECTED の失敗として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete_failed(&ctx.send_queue, POTR_ERR_DISCONNECTED)).Times(1);
    // [Pre-Assert確認_正常系] - 送った 1 件を、成功として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue)).Times(1);

    // Act
    int actual_ret = runQueue(); // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);     // [確認_正常系] - runQueue() の戻り値が POTR_OK であること。
    ASSERT_EQ(1U, single_calls.size()); // [確認_正常系] - 送出したデータグラムが 1 個であること。
    // [確認_正常系] - 送出したデータグラムの DATA の先頭が、2 件目の先頭の 0xB0 であること。
    EXPECT_EQ(0xB0U, single_calls[0][POTR_PACKET_HEADER_SIZE + POTR_PAYLOAD_ELEM_HDR_SIZE]);
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

// GROUP で、破棄の世代が違う同じ相手宛ての DATA を、1 つの外側パケットにまとめないことの確認
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
TEST_F(potrSendThreadUdpBatchTest, group_does_not_pack_entries_of_different_drop_epoch)
{
    // Arrange
    setupN1();                                      // [サブ手順参照 名前=potrSendThreadUdpBatchTest.setupN1]
    ctx.service.type = POTR_TYPE_UNICAST_RAW_GROUP; // [状態] - 通信種別を unicast_raw_group にする。
    peers[0].send_drop_epoch = 3U;                  // [状態] - ピア 5 の破棄の世代を 3 にする。
    addMessage(8U, 0xA0U, 5U);                      // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage]
    addMessage(8U, 0xB0U, 5U);                      // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage]
    entries[0].peer_drop_epoch = 3U;                // [状態] - 1 件目を、世代 3 のときに登録した DATA にする。
    entries[1].peer_drop_epoch = 4U;                // [状態] - 2 件目を、破棄の直後の世代 4 で登録した DATA にする。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 送らない 1 件を、POTR_ERR_DISCONNECTED の失敗として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete_failed(&ctx.send_queue, POTR_ERR_DISCONNECTED)).Times(1);
    // [Pre-Assert確認_正常系] - 送った 1 件を、成功として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue)).Times(1);

    // Act
    int actual_ret = runQueue(); // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);     // [確認_正常系] - runQueue() の戻り値が POTR_OK であること。
    ASSERT_EQ(1U, single_calls.size()); // [確認_正常系] - 送出したデータグラムが 1 個であること。
    // [確認_正常系] - 送出したデータグラムの長さが、ヘッダーと 1 件目の DATA だけの長さであること。
    EXPECT_EQ(POTR_PACKET_HEADER_SIZE + POTR_PAYLOAD_ELEM_HDR_SIZE + 8U, single_calls[0].size());
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

// 途中の断片を送れなかった場合に、同じメッセージの残りの断片を送らず、次のメッセージから送信を再開することの確認
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
TEST_F(potrSendThreadUdpBatchTest, udp_rest_of_message_is_not_sent_after_fragment_failure)
{
    // Arrange
    potr_internal_path_group_result available = {};
    potr_internal_path_group_result disconnected = {};
    available.data_paths = 1U;
    available.selected_paths = 1U;
    disconnected.disconnected = 1U;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR; // [状態] - 通信種別を unicast_bidir にする。
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage 回数=2]
    addMessage(40U * (1400U - POTR_PAYLOAD_ELEM_HDR_SIZE),
               0x10U);     // [状態] - 40 個の断片に分かれるメッセージを登録する。
    addMessage(8U, 0xE0U); // [状態] - 分割されないメッセージを登録する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - potr_internal_path_group_select() が 3 回呼び出されること。(失敗の後の 8 個の断片では送信を試みないことの確認)
    // [Pre-Assert手順] - 2 回目だけ、送れる経路がないことを表す結果を返す。
    EXPECT_CALL(mock_porter, potr_internal_path_group_select(&ctx, nullptr, _))
        .WillOnce(DoAll(SetArgPointee<2>(available), Return(POTR_OK)))
        .WillOnce(DoAll(SetArgPointee<2>(disconnected), Return(POTR_OK)))
        .WillOnce(DoAll(SetArgPointee<2>(available), Return(POTR_OK)));
    // [Pre-Assert確認_異常系] - potr_internal_send_queue_complete_failed() が、POTR_ERR_DISCONNECTED を指定して 24 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete_failed(&ctx.send_queue, POTR_ERR_DISCONNECTED))
        .Times(24);
    // [Pre-Assert確認_正常系] - potr_internal_send_queue_complete() が 17 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue)).Times(17);

    // Act
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    int actual_ret = runQueue();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);        // [確認_正常系] - runQueue() の戻り値が POTR_OK であること。
    ASSERT_EQ(1U, multi_calls.size());     // [確認_正常系] - multi_calls.size() の戻り値が 1 であること。
    EXPECT_EQ(16U, multi_calls[0].size()); // [確認_正常系] - multi_calls[0].size() の戻り値が 16 であること。
    ASSERT_EQ(1U, single_calls.size());    // [確認_正常系] - single_calls.size() の戻り値が 1 であること。
    // [確認_正常系] - 最後に送ったデータグラムの本文の先頭が、次のメッセージの先頭の 0xE0 であること。
    EXPECT_EQ(0xE0U, single_calls[0][POTR_PACKET_HEADER_SIZE + POTR_PAYLOAD_ELEM_HDR_SIZE]);
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

// N:1 で、あるピア宛ての途中の断片を送れなかった場合に、そのピア宛ての残りの断片だけを送らないことの確認
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
TEST_F(potrSendThreadUdpBatchTest, n1_rest_of_message_is_not_sent_after_fragment_failure)
{
    // Arrange
    potr_internal_path_group_result available = {};
    potr_internal_path_group_result disconnected = {};
    available.data_paths = 1U;
    available.selected_paths = 1U;
    disconnected.disconnected = 1U;
    setupN1(); // [サブ手順参照 名前=potrSendThreadUdpBatchTest.setupN1]
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage 回数=3]
    addMessage(40U * (1400U - POTR_PAYLOAD_ELEM_HDR_SIZE), 0x10U,
               5U);            // [状態] - ピア 5 宛てに、40 個の断片に分かれるメッセージを登録する。
    addMessage(8U, 0xD0U, 6U); // [状態] - ピア 6 宛てに、分割されないメッセージを登録する。
    addMessage(8U, 0xE0U, 5U); // [状態] - ピア 5 宛てに、分割されないメッセージを登録する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - ピア 5 の potr_internal_path_group_select() が 3 回呼び出されること。(失敗の後の 8 個の断片では送信を試みないことの確認)
    // [Pre-Assert手順] - 2 回目だけ、送れる経路がないことを表す結果を返す。
    EXPECT_CALL(mock_porter, potr_internal_path_group_select(&ctx, &peers[0], _))
        .WillOnce(DoAll(SetArgPointee<2>(available), Return(POTR_OK)))
        .WillOnce(DoAll(SetArgPointee<2>(disconnected), Return(POTR_OK)))
        .WillOnce(DoAll(SetArgPointee<2>(available), Return(POTR_OK)));
    // [Pre-Assert確認_正常系] - ピア 6 の potr_internal_path_group_select() が 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_path_group_select(&ctx, &peers[1], _)).Times(1);
    // [Pre-Assert確認_異常系] - potr_internal_send_queue_complete_failed() が、POTR_ERR_DISCONNECTED を指定して 24 回呼び出されること。(失敗した 16 個と、送信を試みない 8 個の断片)
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete_failed(&ctx.send_queue, POTR_ERR_DISCONNECTED))
        .Times(24);
    // [Pre-Assert確認_正常系] - potr_internal_send_queue_complete() が 18 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue)).Times(18);

    // Act
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]
    int actual_ret = runQueue();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);                // [確認_正常系] - runQueue() の戻り値が POTR_OK であること。
    EXPECT_EQ(17U, peers[0].send_window.next_seq); // [確認_正常系] - peers[0].send_window.next_seq が 17 であること。
    EXPECT_EQ(1U, peers[1].send_window.next_seq);  // [確認_正常系] - peers[1].send_window.next_seq が 1 であること。
    ASSERT_EQ(2U, single_calls.size());            // [確認_正常系] - single_calls.size() の戻り値が 2 であること。
    // [確認_正常系] - 1 個目のデータグラムの本文の先頭が、ピア 6 宛ての 0xD0 であること。
    EXPECT_EQ(0xD0U, single_calls[0][POTR_PACKET_HEADER_SIZE + POTR_PAYLOAD_ELEM_HDR_SIZE]);
    // [確認_正常系] - 2 個目のデータグラムの本文の先頭が、ピア 5 宛ての次のメッセージの 0xE0 であること。
    EXPECT_EQ(0xE0U, single_calls[1][POTR_PACKET_HEADER_SIZE + POTR_PAYLOAD_ELEM_HDR_SIZE]);
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

// N:1 で、抑制中のピア宛ての途中の断片を保留できずに失った場合に、抑制の解除後、失った断片より前だけを送ることの確認
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
TEST_F(potrSendThreadUdpBatchTest, n1_rest_of_message_is_not_sent_after_deferred_fragment_is_lost)
{
    // Arrange
    cplat_atomic_i32 suppressed;
    cplat_atomic_i32 released;
    cplat_atomic_store_i32(&suppressed, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&released, 0, CPLAT_MEMORY_ORDER_RELAXED);
    std::vector<std::pair<uint64_t, int>> released_results;
    uint64_t next_ticket = 0U;
    setupN1(); // [サブ手順参照 名前=potrSendThreadUdpBatchTest.setupN1]
    // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage 回数=2]
    addMessage(3U * (1400U - POTR_PAYLOAD_ELEM_HDR_SIZE), 0x10U,
               5U);            // [状態] - ピア 5 宛てに、3 個の断片に分かれるメッセージを登録する。
    addMessage(8U, 0xE0U, 5U); // [状態] - ピア 5 宛てに、分割されないメッセージを登録する。
    queue.assign(entries.begin(), entries.end());
    cplat_atomic_store_i32(&ctx.flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELAXED);
    // [状態] - 抑制の要求または送出上限を保持しているピアが 1 つあるものとする。
    // [状態] - ピア 5 の抑制の状態を、テストから切り替えられるようにする (最初は抑制中)。
    ON_CALL(mock_porter, potr_internal_flow_control_peer_state(&ctx, 5U, _, _, _))
        .WillByDefault([&](potr_context *, potr_peer_id, cplat_monotonic_time, int *, uint32_t *)
                       { return (int)cplat_atomic_load_i32(&suppressed, CPLAT_MEMORY_ORDER_ACQUIRE); });
    // [状態] - 保留中の再確認では、模擬キューの先頭を参照する。空なら、ピア 5 の抑制を解いて時間切れを返す。
    ON_CALL(mock_porter, potr_internal_send_queue_peek_timed(&ctx.send_queue, _, _))
        .WillByDefault(
            [&](potr_internal_send_queue *, potr_internal_payload_elem *out, cplat_timespan)
            {
                if (queue.empty())
                {
                    cplat_atomic_store_i32(&suppressed, 0, CPLAT_MEMORY_ORDER_RELEASE);
                }
                return peekFront(out, POTR_ERR_TIMEOUT);
            });
    // [状態] - &ctx.send_queue を指定した potr_internal_send_queue_defer() から、1 ずつ増える番号を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_defer(&ctx.send_queue))
        .WillByDefault([&](potr_internal_send_queue *) { return ++next_ticket; });
    // [状態] - 保留の完了の番号と結果を記録し、回数をテストから検出できるようにする。
    ON_CALL(mock_porter, potr_internal_send_queue_complete_deferred(&ctx.send_queue, _, _))
        .WillByDefault(
            [&](potr_internal_send_queue *, uint64_t ticket, int result)
            {
                released_results.emplace_back(ticket, result);
                (void)cplat_atomic_fetch_add_i32(&released, 1, CPLAT_MEMORY_ORDER_ACQ_REL);
            });

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_malloc() が 4 回呼び出されること。
    // [Pre-Assert手順] - 2 個目の断片の保留だけ、領域の確保を失敗させる。
    EXPECT_CALL(mock_cplat, cplat_malloc(_))
        .WillOnce([](size_t size) { return delegate_real_cplat_malloc(size); })
        .WillOnce(Return(nullptr))
        .WillRepeatedly([](size_t size) { return delegate_real_cplat_malloc(size); });
    // [Pre-Assert確認_異常系] - potr_internal_send_queue_complete_failed() が、POTR_ERR_OUT_OF_MEMORY を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete_failed(&ctx.send_queue, POTR_ERR_OUT_OF_MEMORY))
        .Times(1);

    // Act
    int actual_ret = potr_internal_send_thread_start(&ctx); // [手順] - 送信スレッドを開始する。
    // [手順] - 保留した 3 件が解放されるまで待つ。
    while (cplat_atomic_load_i32(&released, CPLAT_MEMORY_ORDER_ACQUIRE) < 3)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    potr_internal_send_thread_stop(&ctx); // [手順] - 送信スレッドを停止して終了を待つ。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - potr_internal_send_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(2U, single_calls.size()); // [確認_異常系] - single_calls.size() の戻り値が 2 であること。
    // [確認_正常系] - 1 個目のデータグラムの本文の先頭が、1 個目の断片の先頭の 0x10 であること。
    EXPECT_EQ(0x10U, single_calls[0][POTR_PACKET_HEADER_SIZE + POTR_PAYLOAD_ELEM_HDR_SIZE]);
    // [確認_正常系] - 2 個目のデータグラムの本文の先頭が、次のメッセージの先頭の 0xE0 であること。
    EXPECT_EQ(0xE0U, single_calls[1][POTR_PACKET_HEADER_SIZE + POTR_PAYLOAD_ELEM_HDR_SIZE]);
    // [確認_異常系] - 送った断片と次のメッセージが成功、送らなかった最後の断片が、失った断片の理由の POTR_ERR_OUT_OF_MEMORY であること。
    EXPECT_EQ((std::vector<std::pair<uint64_t, int>>{{1U, POTR_OK}, {2U, POTR_ERR_OUT_OF_MEMORY}, {3U, POTR_OK}}),
              released_results);
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

namespace
{

/** 相手ごとに送る種別で、送れなかった理由を作る方法です。 */
enum class PeerFailure
{
    NoActiveGroup, /**< N:1 で、送れる経路グループがない。 */
    SelectError,   /**< N:1 で、経路グループの選択が POTR_ERR_IO を返す。 */
    NoOpenPath,    /**< GROUP で、開いている経路がない。 */
    SealError,     /**< GROUP の証明書方式で、鍵の取得が POTR_ERR_UNKNOWN を返す。 */
    NoCertificate, /**< GROUP の証明書方式で、鍵を確立していない。 */
    UnknownPeer,   /**< GROUP で、相手が解放済みである。 */
    SendtoError    /**< GROUP で、UDP の送出が POTR_ERR_IO を返す。 */
};

/** 相手ごとに送る種別の送信の結果を確かめる組です。 */
struct PeerResultParam
{
    const char *name;
    PeerFailure failure;
    int expected;
};

void PrintTo(const PeerResultParam &, std::ostream *);
void PrintTo(const PeerResultParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", expected: " << p.expected;
}

} // namespace

class potrSendThreadPeerResultTest : public potrSendThreadUdpBatchTest, public WithParamInterface<PeerResultParam>
{
};

// 相手ごとに送る種別で、相手へ送れなかったエントリを、その理由の失敗として完了させることの確認 (AC-13)
// GROUP は再送をしないため、すべての経路で UDP の送出に失敗したエントリも、失敗として扱う。
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.SetUp]
TEST_P(potrSendThreadPeerResultTest, records_reason_of_unsent_entry)
{
    // Arrange
    const PeerResultParam &param = GetParam();
    std::vector<int> completed;
    setupN1(); // [サブ手順参照 名前=potrSendThreadUdpBatchTest.setupN1]
    delegate_real_cplat_local_lock_create(&ctx.certificate_mutex);
    peers[0].certificate.established = 1;
    if (param.failure != PeerFailure::NoActiveGroup && param.failure != PeerFailure::SelectError)
    {
        ctx.service.type = POTR_TYPE_UNICAST_RAW_GROUP;
    } // [状態] - param.failure に合わせて、通信種別を unicast_bidir_n1 か unicast_raw_group にする。
    if (param.failure == PeerFailure::NoActiveGroup)
    {
        potr_internal_path_group_result disconnected = {};
        disconnected.disconnected = 1U;
        // [状態] - potr_internal_path_group_select() から、送れる経路グループがないことを表す結果を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_path_group_select(&ctx, &peers[0], _))
            .WillByDefault(DoAll(SetArgPointee<2>(disconnected), Return(POTR_OK)));
    }
    else if (param.failure == PeerFailure::SelectError)
    {
        // [状態] - potr_internal_path_group_select() から POTR_ERR_IO を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_path_group_select(&ctx, &peers[0], _)).WillByDefault(Return(POTR_ERR_IO));
    }
    else if (param.failure == PeerFailure::NoOpenPath)
    {
        ctx.sock[0] = CPLAT_INVALID_SOCKET; // [状態] - 経路 0 のソケットを開いていないものとする。
    }
    else if (param.failure == PeerFailure::SealError)
    {
        ctx.service.auth = POTR_AUTH_CERT;
        // [状態] - 証明書方式とし、potr_internal_certificate_key_for_peer() から POTR_ERR_UNKNOWN を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_certificate_key_for_peer(_, _, _, _))
            .WillByDefault(Return(POTR_ERR_UNKNOWN));
    }
    else if (param.failure == PeerFailure::NoCertificate)
    {
        ctx.service.auth = POTR_AUTH_CERT;
        peers[0].certificate.established = 0; // [状態] - 証明書方式とし、鍵を確立していない状態にする。
    }
    else if (param.failure == PeerFailure::UnknownPeer)
    {
        // [状態] - ピア 5 が解放済みで、見つからないものとする。
        ON_CALL(mock_porter, potr_internal_peer_find_by_id(&ctx, 5U)).WillByDefault(Return(nullptr));
    }
    else
    {
        // [状態] - potr_internal_udp_sendto() から POTR_ERR_IO を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _)).WillByDefault(Return(POTR_ERR_IO));
    }
    // [状態] - potr_internal_send_queue_complete() で、POTR_OK を completed へ残すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue))
        .WillByDefault([&](potr_internal_send_queue *) { completed.push_back(POTR_OK); });
    // [状態] - potr_internal_send_queue_complete_failed() で、渡された結果を completed へ残すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_complete_failed(&ctx.send_queue, _))
        .WillByDefault([&](potr_internal_send_queue *, int error) { completed.push_back(error); });
    addMessage(8U, 0xA0U, 5U); // [サブ手順参照 名前=potrSendThreadUdpBatchTest.addMessage]

    // Pre-Assert

    // Act
    int actual_ret = runQueue(); // [サブ手順参照 名前=potrSendThreadUdpBatchTest.runQueue]

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - runQueue() の戻り値が POTR_OK であること。
    // [確認_正常系] - 登録した 1 件を、param.expected の結果で完了させること。
    EXPECT_EQ((std::vector<int>{param.expected}), completed);

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.certificate_mutex);
}
// [サブ手順参照 名前=potrSendThreadUdpBatchTest.TearDown]

INSTANTIATE_TEST_SUITE_P(
    Results, potrSendThreadPeerResultTest,
    Values(PeerResultParam{"n1_no_active_group", PeerFailure::NoActiveGroup, POTR_ERR_DISCONNECTED},
           PeerResultParam{"n1_select_error", PeerFailure::SelectError, POTR_ERR_IO},
           PeerResultParam{"group_no_open_path", PeerFailure::NoOpenPath, POTR_ERR_DISCONNECTED},
           PeerResultParam{"group_seal_error", PeerFailure::SealError, POTR_ERR_UNKNOWN},
           PeerResultParam{"group_no_certificate", PeerFailure::NoCertificate, POTR_ERR_DISCONNECTED},
           PeerResultParam{"group_unknown_peer", PeerFailure::UnknownPeer, POTR_ERR_DISCONNECTED},
           PeerResultParam{"group_sendto_error", PeerFailure::SendtoError, POTR_ERR_IO}),
    [](const TestParamInfo<PeerResultParam> &param_info) { return std::string(param_info.param.name); });
