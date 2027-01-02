#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/porter_result.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/protocol/window.h>
#include <cplat/net/byteorder.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <ostream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace testing;

namespace
{

constexpr size_t kOwnLimit = 1400U;
constexpr uint32_t kFragmentFlags = POTR_FLAG_MORE_FRAG | POTR_FLAG_CONTINUATION;

/* 送出した外側パケットに入っていた 1 個のエレメント。 */
struct SentElement
{
    uint32_t flags;
    uint32_t size;
    std::vector<uint8_t> data;
};

/* 送出した外側パケット 1 個。 */
struct SentPacket
{
    potr_peer_id peer_id;
    size_t payload_size;
    std::vector<SentElement> elements;
};

/** 相手の値に合わせて分ける構成と、期待するパケットの数の組です。 */
struct SplitParam
{
    const char *name;
    potr_type type;
    int encrypt_enabled;
    size_t batch_cap;
    size_t message_size;
    uint32_t peer_limit;
    int _pad = 0;
    size_t expected_packets;
};

void PrintTo(const SplitParam &, std::ostream *);
void PrintTo(const SplitParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", encrypt_enabled: " << p.encrypt_enabled
        << ", batch_cap: " << p.batch_cap << ", message_size: " << p.message_size << ", peer_limit: " << p.peer_limit
        << ", expected_packets: " << p.expected_packets;
}

std::vector<uint8_t> make_data(size_t size, uint8_t seed)
{
    std::vector<uint8_t> data(size);

    for (size_t i = 0U; i < size; i++)
    {
        data[i] = static_cast<uint8_t>(seed + i * 7U + (i >> 8U));
    }

    return data;
}

} // namespace

// 送る直前の分割の確認用 fixture。送信キューを模擬し、送出した外側パケットの中身と、完了の記録を残す。
class potrSendThreadSplitTest : public TestWithParam<SplitParam>
{
  protected:
    // [サブ手順 名前=potrSendThreadSplitTest.SetUp]
    void SetUp() override
    {
        memset(&ctx, 0, sizeof(ctx));
        delegate_real_cplat_local_lock_create(&ctx.send_window_mutex);
        delegate_real_cplat_local_lock_create(&ctx.peers_mutex);
        delegate_real_cplat_local_lock_create(&ctx.callback_mutex);
        delegate_real_cplat_local_lock_create(&ctx.tcp_send_mutex[0]);
        wire_buf.assign(POTR_PACKET_HEADER_SIZE + kOwnLimit, 0U);
        sealed_buf.assign(POTR_PACKET_HEADER_SIZE + kOwnLimit + POTR_CRYPTO_TAG_SIZE, 0U);
        batch_plain_buf.assign(POTR_SEND_BATCH_MAX_PACKETS * kOwnLimit, 0U);
        batch_wire_buf.assign(POTR_SEND_BATCH_MAX_PACKETS * sealed_buf.size(), 0U);
        ctx.global.max_payload = kOwnLimit;
        ctx.crypto_buf = sealed_buf.data();
        ctx.crypto_buf_size = sealed_buf.size();
        ctx.send_wire_buf = wire_buf.data();
        ctx.send_batch_plain_buf = batch_plain_buf.data();
        ctx.send_batch_wire_buf = batch_wire_buf.data();
        ctx.n_path = 1;
        ctx.sock[0] = static_cast<cplat_socket>(5);
        ctx.tcp_conn_fd[0] = static_cast<cplat_socket>(7);
        cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);

        for (size_t i = 0U; i < sizeof(ctx.service.encrypt_key); i++)
        {
            ctx.service.encrypt_key[i] = static_cast<uint8_t>(0xA0U + i);
        }

        // [状態] - 自局の上限が 1,400 の unicast_bidir とする。
        use_type(POTR_TYPE_UNICAST_BIDIR, POTR_SEND_BATCH_MAX_PACKETS);

        for (size_t i = 0U; i < 2U; i++)
        {
            peers[i] = {};
            peers[i].active = 1;
            peers[i].peer_id = static_cast<potr_peer_id>(5U + i);
            peers[i].dest_addr[0].address = 0x0100007FU;
            peers[i].dest_addr[0].port = cplat_hton16(static_cast<uint16_t>(9000U + i));
            delegate_real_cplat_local_lock_create(&peers[i].send_window_mutex);
        }

        // [状態] - ピア 5 とピア 6 を、lost_peer に指定されていない間だけ検索できるようにする。
        ON_CALL(mock_porter, potr_internal_peer_find_by_id(&ctx, _))
            .WillByDefault(
                [this](const potr_context *, potr_peer_id id)
                { return (id == lost_peer || id < 5U || id > 6U) ? nullptr : &peers[static_cast<size_t>(id - 5U)]; });

        // [状態] - DATA を控えに保持するときに、送信の通番を進め、送った時点で相手に届いたものとする。
        ON_CALL(mock_porter, potr_internal_window_send_push(_, _))
            .WillByDefault(
                [this](potr_internal_window *window, const potr_packet *)
                {
                    window->next_seq++;
                    confirm_sent(window);
                    return POTR_OK;
                });
        prepare_queue(); // [状態] - 送信キューを模擬し、完了の記録を、記録した順に残す。
        prepare_sends(); // [状態] - UDP と TCP の送出を成功させ、送出した外側パケットの中身を残す。
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrSendThreadSplitTest.TearDown]
    void TearDown() override
    {
        for (potr_internal_peer_context &peer : peers)
        {
            delegate_real_cplat_local_lock_dispose(peer.send_window_mutex);
        }

        delegate_real_cplat_local_lock_dispose(ctx.tcp_send_mutex[0]);
        delegate_real_cplat_local_lock_dispose(ctx.callback_mutex);
        delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
        delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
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

    void prepare_queue()
    {
        ON_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
            .WillByDefault([this](potr_internal_send_queue *, potr_internal_payload_elem *out, cplat_atomic_i32 *)
                           { return take_front(out, 1, POTR_ERR_CANCELED); });
        ON_CALL(mock_porter, potr_internal_send_queue_try_pop(&ctx.send_queue, _))
            .WillByDefault([this](potr_internal_send_queue *, potr_internal_payload_elem *out)
                           { return take_front(out, 1, POTR_ERR_EMPTY); });
        ON_CALL(mock_porter, potr_internal_send_queue_peek(&ctx.send_queue, _))
            .WillByDefault([this](potr_internal_send_queue *, potr_internal_payload_elem *out)
                           { return take_front(out, 0, POTR_ERR_EMPTY); });
        ON_CALL(mock_porter, potr_internal_send_queue_peek_timed(&ctx.send_queue, _, _))
            .WillByDefault(
                [this](potr_internal_send_queue *, potr_internal_payload_elem *out, cplat_timespan)
                {
                    if (queue.empty() && on_idle)
                    {
                        on_idle();
                    }
                    return take_front(out, 0, POTR_ERR_TIMEOUT);
                });
        ON_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue))
            .WillByDefault([this](potr_internal_send_queue *) { record_completion(POTR_OK); });
        ON_CALL(mock_porter, potr_internal_send_queue_complete_failed(&ctx.send_queue, _))
            .WillByDefault([this](potr_internal_send_queue *, int result) { record_completion(result); });
        ON_CALL(mock_porter, potr_internal_send_queue_defer(&ctx.send_queue))
            .WillByDefault([this](potr_internal_send_queue *) { return ++next_ticket; });
        ON_CALL(mock_porter, potr_internal_send_queue_complete_deferred(&ctx.send_queue, _, _))
            .WillByDefault(
                [this](potr_internal_send_queue *, uint64_t ticket, int result)
                {
                    deferred_completions.emplace_back(ticket, result);
                    completed.fetch_add(1U);
                });
    }

    void prepare_sends()
    {
        ON_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
            .WillByDefault(
                [this](potr_context *, int, const void *buf, size_t size, const cplat_ipv4_endpoint *endpoint,
                       cplat_error *)
                {
                    batch_sizes.push_back(1U);
                    record_packet(static_cast<const uint8_t *>(buf), size, endpoint);
                    after_batch();
                    return POTR_OK;
                });
        ON_CALL(mock_porter, potr_internal_udp_sendto_multi(_, _, _, _, _))
            .WillByDefault(
                [this](potr_context *, int, const cplat_socket_datagram *datagrams, size_t count, int *results_out)
                {
                    batch_sizes.push_back(count);
                    for (size_t i = 0U; i < count; i++)
                    {
                        record_packet(static_cast<const uint8_t *>(datagrams[i].buf), datagrams[i].size,
                                      datagrams[i].endpoint);
                        results_out[i] = POTR_OK;
                    }
                    after_batch();
                    return POTR_OK;
                });
        ON_CALL(mock_porter, potr_internal_tcp_send_all_locked(&ctx, 0, _, _, _, _))
            .WillByDefault(
                [this](potr_context *, int, const void *buf, size_t size, size_t *, cplat_error *)
                {
                    const uint8_t *bytes = static_cast<const uint8_t *>(buf);
                    size_t offset = 0U;
                    size_t count = 0U;
                    while (offset < size)
                    {
                        uint16_t payload_size = 0U;
                        std::memcpy(&payload_size, bytes + offset + POTR_PACKET_PAYLOAD_SIZE_OFFSET,
                                    sizeof(payload_size));
                        const size_t frame_size = POTR_PACKET_HEADER_SIZE + cplat_ntoh16(payload_size);
                        record_packet(bytes + offset, frame_size, nullptr);
                        offset += frame_size;
                        count++;
                    }
                    batch_sizes.push_back(count);
                    after_batch();
                    return POTR_OK;
                });
    }

    void record_completion(int result)
    {
        completions.push_back(result);
        completed.fetch_add(1U);
    }

    void after_batch()
    {
        completions_at_batch.push_back(completions.size() + deferred_completions.size());

        if (on_batch)
        {
            on_batch(batch_sizes.size());
        }
    }

    void use_type(potr_type type, size_t batch_cap)
    {
        ctx.service.type = type;
        ctx.role = POTR_ROLE_SENDER;
        ctx.is_multi_peer = is_multi_peer_type(type) ? 1 : 0;
        ctx.send_batch_cap = batch_cap;
        cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELAXED);
    }

    static bool is_multi_peer_type(potr_type type)
    {
        return type == POTR_TYPE_UNICAST_BIDIR_N1 || type == POTR_TYPE_UNICAST_RAW_GROUP;
    }

    // すべての相手の値を limit にする。
    void set_peer_limit(uint32_t limit)
    {
        cplat_atomic_store_u32(&ctx.peer_payload_limit, limit, CPLAT_MEMORY_ORDER_RELEASE);
        cplat_atomic_store_u32(&peers[0].payload_limit, limit, CPLAT_MEMORY_ORDER_RELEASE);
        cplat_atomic_store_u32(&peers[1].payload_limit, limit, CPLAT_MEMORY_ORDER_RELEASE);
    }

    // [サブ手順 名前=potrSendThreadSplitTest.addMessage]
    // 送信 API と同じ規則で、自局の上限の大きさの断片に分けて、送信キューへ登録する。
    void addMessage(size_t size, uint8_t seed, potr_peer_id peer_id = POTR_PEER_NA, uint32_t extra_flags = 0U)
    {
        size_t capacity = kOwnLimit - POTR_PAYLOAD_ELEM_HDR_SIZE;
        size_t offset = 0U;

        if (ctx.service.encrypt_enabled != 0)
        {
            capacity -= POTR_CRYPTO_TAG_SIZE;
        }

        messages.push_back(make_data(size, seed));

        while (offset < size)
        {
            potr_internal_payload_elem entry = {};
            const size_t chunk = (std::min)(capacity, size - offset);
            uint32_t flags = extra_flags;

            if (offset + chunk < size)
            {
                flags |= POTR_FLAG_MORE_FRAG;
            }

            if (offset != 0U)
            {
                flags |= POTR_FLAG_CONTINUATION;
            }

            entry.peer_id = peer_id;
            entry.flags = static_cast<uint16_t>(flags);
            entry.payload_size = static_cast<uint16_t>(chunk);
            entry.payload = messages.back().data() + offset;
            queue.push_back(entry);
            offset += chunk;
        }
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrSendThreadSplitTest.runQueue]
    int runQueue()
    {
        const size_t n_entries = queue.size();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);

        completed.store(0U);
        const int ret = potr_internal_send_thread_start(&ctx); // [手順] - 送信スレッドを開始する。

        // [手順] - 登録したすべてのエントリの完了が記録されるまで待つ。
        while (completed.load() < n_entries && std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        potr_internal_send_thread_stop(&ctx); // [手順] - 送信スレッドを停止して終了を待つ。

        return ret;
    }
    // [サブ手順終了]

    int take_front(potr_internal_payload_elem *out, int remove, int empty_result)
    {
        if (queue.empty())
        {
            return empty_result;
        }

        *out = queue.front();

        if (remove != 0)
        {
            queue.pop_front();
        }

        return POTR_OK;
    }

    void record_packet(const uint8_t *wire, size_t size, const cplat_ipv4_endpoint *endpoint)
    {
        SentPacket sent = {};
        potr_packet packet = {};
        std::vector<uint8_t> opened(kOwnLimit);
        potr_packet elem = {};
        size_t offset = 0U;

        sent.payload_size = size - POTR_PACKET_HEADER_SIZE;
        sent.peer_id = (endpoint == nullptr || endpoint == &ctx.dest_addr[0])
                           ? POTR_PEER_NA
                           : ((endpoint->port == cplat_hton16(9000U)) ? static_cast<potr_peer_id>(5U)
                                                                      : static_cast<potr_peer_id>(6U));
        const int parse_ret = potr_internal_packet_parse(&packet, wire, size);
        EXPECT_EQ(POTR_OK, parse_ret);

        if (parse_ret != POTR_OK || (packet.flags & POTR_FLAG_DATA) == 0U)
        {
            return;
        }

        if (ctx.service.encrypt_enabled != 0)
        {
            uint8_t key[POTR_CRYPTO_KEY_SIZE] = {};
            const potr_internal_u128 counter = {packet.tx_counter_high, packet.tx_counter};
            const auto dest_kind = (ctx.service.type == POTR_TYPE_MULTICAST) ? POTR_INTERNAL_PSK_DEST_SHARED
                                                                             : POTR_INTERNAL_PSK_DEST_UNICAST;

            EXPECT_EQ(POTR_OK, potr_internal_psk_derive_session_key(
                                   ctx.service.encrypt_key, packet.service_id, packet.member_id, packet.session_tv_sec,
                                   packet.session_tv_nsec, packet.session_id, dest_kind, 0U,
                                   potr_internal_u128_key_generation(counter), key));
            EXPECT_EQ(POTR_OK, potr_internal_packet_open(&packet, wire, key, opened.data(), opened.size()));
        }
        while (potr_internal_packet_unpack_next(&packet, &offset, &elem) == POTR_OK)
        {
            sent.elements.push_back(
                SentElement{static_cast<uint32_t>(elem.flags) &
                                (POTR_FLAG_MORE_FRAG | POTR_FLAG_CONTINUATION | POTR_FLAG_COMPRESSED),
                            static_cast<uint32_t>(elem.payload_size),
                            std::vector<uint8_t>(elem.payload, elem.payload + elem.payload_size)});
        }

        packets.push_back(sent);
    }

    // 受信側と同じ規則で、peer_id 宛てのメッセージを復元する。
    std::vector<std::vector<uint8_t>> reassemble(potr_peer_id peer_id) const
    {
        std::vector<std::vector<uint8_t>> result;
        std::vector<uint8_t> message;

        for (const SentPacket &packet : packets)
        {
            if (packet.peer_id != peer_id)
            {
                continue;
            }

            for (const SentElement &element : packet.elements)
            {
                if ((element.flags & POTR_FLAG_CONTINUATION) == 0U)
                {
                    message.clear();
                }
                else if (message.empty())
                {
                    continue;
                }

                message.insert(message.end(), element.data.begin(), element.data.end());

                if ((element.flags & POTR_FLAG_MORE_FRAG) == 0U)
                {
                    result.push_back(message);
                    message.clear();
                }
            }
        }

        return result;
    }

    size_t largest_payload(size_t first = 0U) const
    {
        size_t largest = 0U;

        for (size_t i = first; i < packets.size(); i++)
        {
            largest = (std::max)(largest, packets[i].payload_size);
        }

        return largest;
    }

    // 外側パケットごとの、エレメントのデータの長さと印の並び。
    std::vector<std::vector<std::pair<uint32_t, uint32_t>>> layout() const
    {
        std::vector<std::vector<std::pair<uint32_t, uint32_t>>> result;

        for (const SentPacket &packet : packets)
        {
            std::vector<std::pair<uint32_t, uint32_t>> elements;

            for (const SentElement &element : packet.elements)
            {
                elements.emplace_back(element.size, element.flags);
            }

            result.push_back(elements);
        }

        return result;
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx;
    potr_internal_peer_context peers[2];
    potr_peer_id lost_peer = 0U;
    uint64_t next_ticket = 0U;
    std::atomic<size_t> completed{0U};
    std::vector<uint8_t> wire_buf;
    std::vector<uint8_t> sealed_buf;
    std::vector<uint8_t> batch_plain_buf;
    std::vector<uint8_t> batch_wire_buf;
    std::deque<std::vector<uint8_t>> messages;
    std::deque<potr_internal_payload_elem> queue;
    std::vector<SentPacket> packets;
    std::vector<size_t> batch_sizes;
    std::vector<size_t> completions_at_batch;
    std::vector<int> completions;
    std::vector<std::pair<uint64_t, int>> deferred_completions;
    std::function<void(size_t)> on_batch;
    std::function<void()> on_idle;
};

// 相手の値を超えない大きさに分け、余りに同じメッセージの続きを詰め、受信側で元のメッセージに戻ることの確認
// potr-req: id=POTR-MESSAGE-FUNC-013; uuid=06c0cc90-7a7f-479a-91cf-0f1b0b52d71a
TEST_P(potrSendThreadSplitTest, splits_to_peer_limit_and_fills_remainder)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadSplitTest.SetUp]
    const SplitParam &param = GetParam();
    ctx.service.encrypt_enabled = param.encrypt_enabled;
    use_type(param.type, param.batch_cap);
    set_peer_limit(param.peer_limit);

    // [状態] - 通信種別が param.type、相手の値が param.peer_limit、まとめ送りの上限が param.batch_cap の送信者とする。
    const potr_peer_id peer_id = is_multi_peer_type(param.type) ? 5U : POTR_PEER_NA;

    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage]
    addMessage(param.message_size, 0x10U, peer_id); // [状態] - param.message_size バイトのメッセージを登録する。
    const size_t n_entries = queue.size();

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    const int actual_ret = runQueue();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 送信スレッドの開始に成功すること。

    // [確認_正常系] - 認証タグを含むペイロードの長さが、相手の値を超えないこと。
    EXPECT_GE(static_cast<size_t>(param.peer_limit), largest_payload());

    // [確認_正常系] - 外側パケットの数が param.expected_packets であること。
    EXPECT_EQ(param.expected_packets, packets.size());

    // [確認_正常系] - 受信側の規則で復元すると、元のメッセージ 1 件になること。
    EXPECT_EQ((std::vector<std::vector<uint8_t>>{messages[0]}), reassemble(peer_id));

    // [確認_正常系] - 登録した件数と同じ回数だけ、成功として完了を記録すること。
    EXPECT_EQ(std::vector<int>(n_entries, POTR_OK), completions);
}
// [サブ手順参照 名前=potrSendThreadSplitTest.TearDown]

INSTANTIATE_TEST_SUITE_P(
    Configurations, potrSendThreadSplitTest,
    Values(SplitParam{"bidir_same_limit", POTR_TYPE_UNICAST_BIDIR, 0, 16U, 5000U, 1400U, 0, 4U},
           SplitParam{"bidir_one_byte_smaller", POTR_TYPE_UNICAST_BIDIR, 0, 16U, 5000U, 1399U, 0, 4U},
           SplitParam{"bidir_1276", POTR_TYPE_UNICAST_BIDIR, 0, 16U, 13940U, 1276U, 0, 12U},
           SplitParam{"bidir_1276_encrypted", POTR_TYPE_UNICAST_BIDIR, 1, 16U, 13940U, 1276U, 0, 12U},
           SplitParam{"bidir_1276_without_batch", POTR_TYPE_UNICAST_BIDIR, 0, 0U, 13940U, 1276U, 0, 12U},
           SplitParam{"bidir_minimum", POTR_TYPE_UNICAST_BIDIR, 0, 16U, 13940U, 64U, 0, 242U},
           SplitParam{"bidir_single_entry_minimum", POTR_TYPE_UNICAST_BIDIR, 0, 16U, 1394U, 64U, 0, 25U},
           SplitParam{"oneway_600", POTR_TYPE_UNICAST, 0, 16U, 5000U, 600U, 0, 9U},
           SplitParam{"multicast_600_encrypted", POTR_TYPE_MULTICAST, 1, 16U, 5000U, 600U, 0, 9U},
           SplitParam{"tcp_1276", POTR_TYPE_TCP_BIDIR, 0, 16U, 13940U, 1276U, 0, 12U},
           SplitParam{"tcp_600_encrypted", POTR_TYPE_TCP, 1, 16U, 5000U, 600U, 0, 9U},
           SplitParam{"tcp_600_without_batch", POTR_TYPE_TCP, 0, 0U, 5000U, 600U, 0, 9U},
           SplitParam{"n1_1276", POTR_TYPE_UNICAST_BIDIR_N1, 0, 16U, 13940U, 1276U, 0, 12U},
           SplitParam{"n1_1276_encrypted", POTR_TYPE_UNICAST_BIDIR_N1, 1, 16U, 13940U, 1276U, 0, 12U},
           SplitParam{"n1_minimum_without_batch", POTR_TYPE_UNICAST_BIDIR_N1, 0, 0U, 1394U, 64U, 0, 25U},
           SplitParam{"group_600", POTR_TYPE_UNICAST_RAW_GROUP, 0, 16U, 5000U, 600U, 0, 9U}),
    [](const TestParamInfo<SplitParam> &param_info) { return std::string(param_info.param.name); });

class potrSendThreadSplitRuleTest : public potrSendThreadSplitTest
{
};

// 分けた断片の印と、分けたメッセージの後に続く単体のメッセージの詰め合わせの確認
// [サブ手順参照 名前=potrSendThreadSplitTest.SetUp]
TEST_F(potrSendThreadSplitRuleTest, pieces_keep_flags_and_following_message_is_packed)
{
    // Arrange
    set_peer_limit(100U); // [状態] - 相手の値を 100 とする。

    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage 回数=4]
    // [状態] - 圧縮済みで 200 バイトのメッセージを登録する。
    addMessage(200U, 0x10U, POTR_PEER_NA, POTR_FLAG_COMPRESSED);
    addMessage(20U, 0x20U); // [状態] - 20 バイトのメッセージを登録する。
    addMessage(94U, 0x30U); // [状態] - 相手の値ちょうどのエレメントになる 94 バイトのメッセージを登録する。
    addMessage(95U, 0x40U); // [状態] - 相手の値を 1 バイト超える 95 バイトのメッセージを登録する。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    (void)runQueue();

    // Assert
    // [確認_正常系] - 圧縮の印をすべての断片が持ち、最後の断片の後に次のメッセージを詰め、ちょうどのメッセージは分けないこと。
    EXPECT_EQ((std::vector<std::vector<std::pair<uint32_t, uint32_t>>>{
                  {{94U, POTR_FLAG_COMPRESSED | POTR_FLAG_MORE_FRAG}},
                  {{94U, POTR_FLAG_COMPRESSED | kFragmentFlags}},
                  {{12U, POTR_FLAG_COMPRESSED | POTR_FLAG_CONTINUATION}, {20U, 0U}},
                  {{94U, 0U}},
                  {{94U, POTR_FLAG_MORE_FRAG}},
                  {{1U, POTR_FLAG_CONTINUATION}}}),
              layout());

    // [確認_正常系] - 4 件の完了を、1 回ずつ成功として記録すること。
    EXPECT_EQ(std::vector<int>(4U, POTR_OK), completions);
}
// [サブ手順参照 名前=potrSendThreadSplitTest.TearDown]

// 1 件の途中でまとめ送りの上限に達した場合に、許可の数を確かめ直して続きを送り、完了を最後に 1 回だけ記録することの確認
// [サブ手順参照 名前=potrSendThreadSplitTest.SetUp]
TEST_F(potrSendThreadSplitRuleTest, entry_over_batch_is_continued_within_allowance)
{
    // Arrange
    set_peer_limit(64U);

    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage 回数=2]
    addMessage(8U, 0x10U);

    // [状態] - 相手の値を 64 とし、1 件で 25 個に分かれるメッセージを、短いメッセージの後に登録する。
    addMessage(1394U, 0x20U);
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD, CPLAT_MEMORY_ORDER_RELAXED);
    int judged = 0;

    // [状態] - 相手から送出上限を受けていて、送出できる数を、1 回目は 1 個、以降は 7 個と判定するものとする。
    ON_CALL(mock_porter, potr_internal_flow_control_suppressed(&ctx, _, _, _))
        .WillByDefault(
            [&](potr_context *, cplat_monotonic_time, cplat_timespan *, uint32_t *allowance)
            {
                *allowance = (judged++ == 0) ? 1U : 7U;
                return 0;
            });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    (void)runQueue();

    // Assert
    // [確認_正常系] - 1 回のまとめ送りで、判定した数を超えて送らないこと。
    EXPECT_EQ((std::vector<size_t>{1U, 7U, 7U, 7U, 4U}), batch_sizes);
    EXPECT_EQ(5, judged); // [確認_正常系] - まとめ送りのたびに、送出できる数を判定し直すこと。

    // [確認_正常系] - 短いメッセージの完了は 1 回目の後に、分けた 1 件の完了は最後のまとめ送りの後に記録すること。
    EXPECT_EQ((std::vector<size_t>{0U, 1U, 1U, 1U, 1U}), completions_at_batch);

    // [確認_正常系] - 完了を 1 件に 1 回だけ記録すること。
    EXPECT_EQ((std::vector<int>{POTR_OK, POTR_OK}), completions);

    // [確認_正常系] - 受信側の規則で復元すると、元の 2 件になること。
    EXPECT_EQ((std::vector<std::vector<uint8_t>>{messages[0], messages[1]}), reassemble(POTR_PEER_NA));
}
// [サブ手順参照 名前=potrSendThreadSplitTest.TearDown]

// 送信の途中で相手の値が変わった場合に、次のまとめ送りから新しい値に合わせることの確認
// [サブ手順参照 名前=potrSendThreadSplitTest.SetUp]
TEST_F(potrSendThreadSplitRuleTest, changed_limit_is_applied_from_next_batch)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage]
    // [状態] - 相手の値が分からない間に、40 個の断片に分かれるメッセージを登録する。
    addMessage(40U * (kOwnLimit - POTR_PAYLOAD_ELEM_HDR_SIZE), 0x10U);

    // [状態] - 1 回目のまとめ送りの後に相手の値を 200 とし、2 回目の後に 1,000 へ大きくする。
    on_batch = [this](size_t n_batches)
    {
        if (n_batches == 1U)
        {
            set_peer_limit(200U);
        }
        else if (n_batches == 2U)
        {
            set_peer_limit(1000U);
        }
    };

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    (void)runQueue();

    // Assert
    ASSERT_LT(32U, packets.size()); // [確認_正常系] - 3 回以上のまとめ送りに分かれること。

    // [確認_正常系] - 値が分からない間は、待たずに自局の上限の大きさで送ること。
    EXPECT_EQ(kOwnLimit, packets[0].payload_size);
    EXPECT_EQ(200U, packets[16].payload_size);  // [確認_正常系] - 2 回目のまとめ送りから、200 に合わせること。
    EXPECT_GE(200U, packets[31].payload_size);  // [確認_正常系] - 2 回目のまとめ送りの最後も、200 以下であること。
    EXPECT_EQ(1000U, packets[32].payload_size); // [確認_正常系] - 3 回目のまとめ送りから、1,000 に合わせること。
    EXPECT_GE(1000U, largest_payload(32U));     // [確認_正常系] - 以降は、1,000 を超えないこと。

    // [確認_正常系] - 受信側の規則で復元すると、元のメッセージになること。
    EXPECT_EQ((std::vector<std::vector<uint8_t>>{messages[0]}), reassemble(POTR_PEER_NA));
    EXPECT_EQ(std::vector<int>(40U, POTR_OK), completions); // [確認_正常系] - 40 件の完了を 1 回ずつ記録すること。
}
// [サブ手順参照 名前=potrSendThreadSplitTest.TearDown]

// 1 件の途中の送信に失敗した場合に、その 1 件と同じメッセージの残りを 1 回ずつ失敗とし、次のメッセージを送ることの確認
// [サブ手順参照 名前=potrSendThreadSplitTest.SetUp]
TEST_F(potrSendThreadSplitRuleTest, failure_in_middle_of_entry_completes_once)
{
    // Arrange
    set_peer_limit(64U); // [状態] - 相手の値を 64 とする。
    potr_internal_path_group_result available = {};
    potr_internal_path_group_result disconnected = {};
    available.data_paths = 1U;
    available.selected_paths = 1U;
    disconnected.disconnected = 1U;

    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage 回数=2]
    addMessage(3000U, 0x10U); // [状態] - 3 件に分かれるメッセージを登録する。
    addMessage(8U, 0x20U);    // [状態] - 分割されないメッセージを登録する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - potr_internal_path_group_select() が 3 回呼び出されること。(失敗の後に、同じメッセージの送信を試みないことの確認)
    // [Pre-Assert手順] - 1 件の途中の 2 回目だけ、送れる経路がないことを表す結果を返す。
    EXPECT_CALL(mock_porter, potr_internal_path_group_select(&ctx, nullptr, _))
        .WillOnce(DoAll(SetArgPointee<2>(available), Return(POTR_OK)))
        .WillOnce(DoAll(SetArgPointee<2>(disconnected), Return(POTR_OK)))
        .WillOnce(DoAll(SetArgPointee<2>(available), Return(POTR_OK)));

    // Act
    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    (void)runQueue();

    // Assert
    // [確認_異常系] - 途中まで送った 1 件と残りの 2 件を失敗、次のメッセージを成功として、1 回ずつ記録すること。
    EXPECT_EQ((std::vector<int>{POTR_ERR_DISCONNECTED, POTR_ERR_DISCONNECTED, POTR_ERR_DISCONNECTED, POTR_OK}),
              completions);

    // [確認_正常系] - 受信側の規則で復元すると、次のメッセージだけになること。
    EXPECT_EQ((std::vector<std::vector<uint8_t>>{messages[1]}), reassemble(POTR_PEER_NA));
}
// [サブ手順参照 名前=potrSendThreadSplitTest.TearDown]

// 1 件の途中でサービスが異常終了した場合に、その 1 件を異常の理由で 1 回だけ失敗とすることの確認
// [サブ手順参照 名前=potrSendThreadSplitTest.SetUp]
TEST_F(potrSendThreadSplitRuleTest, fatal_error_in_middle_of_entry_completes_once)
{
    // Arrange
    set_peer_limit(64U); // [状態] - 相手の値を 64 とする。

    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage]
    addMessage(1394U, 0x10U); // [状態] - 1 件で 25 個に分かれるメッセージを登録する。

    // [状態] - 1 回目のまとめ送りの後に、サービスを POTR_ERR_IO の異常とする。
    on_batch = [this](size_t) { cplat_atomic_store_i32(&ctx.fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE); };

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    (void)runQueue();

    // Assert
    EXPECT_EQ((std::vector<size_t>{16U}), batch_sizes); // [確認_異常系] - 異常の後は、続きを送らないこと。

    // [確認_異常系] - 途中の 1 件を、異常の理由で 1 回だけ失敗とすること。
    EXPECT_EQ((std::vector<int>{POTR_ERR_IO}), completions);
}
// [サブ手順参照 名前=potrSendThreadSplitTest.TearDown]

// サービスの終了が始まった場合に、取り出し済みの 1 件を最後まで送って、完了を 1 回だけ記録することの確認
// [サブ手順参照 名前=potrSendThreadSplitTest.SetUp]
TEST_F(potrSendThreadSplitRuleTest, service_stop_in_middle_of_entry_sends_rest)
{
    // Arrange
    set_peer_limit(64U); // [状態] - 相手の値を 64 とする。

    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage]
    addMessage(1394U, 0x10U); // [状態] - 1 件で 25 個に分かれるメッセージを登録する。

    // [状態] - 1 回目のまとめ送りの後に、終了要求を出す。
    on_batch = [this](size_t) { cplat_atomic_store_i32(&ctx.send_thread_running, 0, CPLAT_MEMORY_ORDER_RELEASE); };

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    (void)runQueue();

    // Assert
    EXPECT_EQ((std::vector<size_t>{16U, 9U}), batch_sizes); // [確認_正常系] - 残りの 9 個も送ること。
    EXPECT_EQ((std::vector<int>{POTR_OK}), completions);    // [確認_正常系] - 完了を 1 回だけ、成功として記録すること。
}
// [サブ手順参照 名前=potrSendThreadSplitTest.TearDown]

// 分ける必要がある 1 件は、パッキング待ちの設定があっても待たず、収まる 1 件は待つことの確認
// [サブ手順参照 名前=potrSendThreadSplitTest.SetUp]
TEST_F(potrSendThreadSplitRuleTest, entry_to_be_split_does_not_wait_for_packing)
{
    // Arrange
    set_peer_limit(100U);
    ctx.service.pack_wait.control = POTR_TIME_CONTROL_VALUE;
    ctx.service.pack_wait.value = cplat_timespan{1, 0}; // [状態] - 相手の値を 100、パッキング待ちを 1 秒とする。

    // [状態] - 待つ前に期限が過ぎないよう、cplat_monotonic_time_now() から、出力引数に 1 秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            });

    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage 回数=2]
    addMessage(94U, 0x10U); // [状態] - 相手の値ちょうどのメッセージを登録する。
    addMessage(95U, 0x20U); // [状態] - 相手の値を 1 バイト超えるメッセージを登録する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_send_queue_peek_timed() が、収まる 1 件のために 1 回だけ呼び出されること。
    // [Pre-Assert手順] - 時間切れを返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_peek_timed(&ctx.send_queue, _, _))
        .WillOnce(Return(POTR_ERR_TIMEOUT));

    // Act
    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    (void)runQueue();

    // Assert
    // [確認_正常系] - 1 件目を分けずに送り、2 件目を 2 個に分けて送ること。
    EXPECT_EQ((std::vector<std::vector<std::pair<uint32_t, uint32_t>>>{
                  {{94U, 0U}}, {{94U, POTR_FLAG_MORE_FRAG}}, {{1U, POTR_FLAG_CONTINUATION}}}),
              layout());
    EXPECT_EQ((std::vector<int>{POTR_OK, POTR_OK}), completions); // [確認_正常系] - 完了を 1 回ずつ記録すること。
}
// [サブ手順参照 名前=potrSendThreadSplitTest.TearDown]

// パッキング待ちで、相手の値まで後続のメッセージを詰めることの確認
// [サブ手順参照 名前=potrSendThreadSplitTest.SetUp]
TEST_F(potrSendThreadSplitRuleTest, pack_wait_fills_up_to_peer_limit)
{
    // Arrange
    set_peer_limit(100U);
    ctx.service.pack_wait.control = POTR_TIME_CONTROL_VALUE;
    ctx.service.pack_wait.value = cplat_timespan{1, 0}; // [状態] - 相手の値を 100、パッキング待ちを 1 秒とする。

    // [状態] - 待つ前に期限が過ぎないよう、cplat_monotonic_time_now() から、出力引数に 1 秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            });

    // [状態] - エレメントが 50 バイトになるメッセージを 3 件登録する。
    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage 回数=3]
    addMessage(44U, 0x10U);
    addMessage(44U, 0x20U);
    addMessage(44U, 0x30U);

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    (void)runQueue();

    // Assert
    // [確認_正常系] - 1 個目に、相手の値ちょうどの 2 件を詰め、2 個目に残りの 1 件を入れること。
    EXPECT_EQ((std::vector<std::vector<std::pair<uint32_t, uint32_t>>>{{{44U, 0U}, {44U, 0U}}, {{44U, 0U}}}), layout());
    EXPECT_EQ(std::vector<int>(3U, POTR_OK), completions); // [確認_正常系] - 3 件の完了を 1 回ずつ記録すること。
}
// [サブ手順参照 名前=potrSendThreadSplitTest.TearDown]

// N:1 で、ピアごとの値に合わせ、値の大きいピアへ送る大きさを変えないことの確認
// [サブ手順参照 名前=potrSendThreadSplitTest.SetUp]
TEST_F(potrSendThreadSplitRuleTest, n1_peers_have_own_limit)
{
    // Arrange
    use_type(POTR_TYPE_UNICAST_BIDIR_N1, POTR_SEND_BATCH_MAX_PACKETS);
    cplat_atomic_store_u32(&peers[0].payload_limit, 600U, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_u32(&peers[1].payload_limit, 9000U, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_u32(&ctx.peer_payload_limit, 64U, CPLAT_MEMORY_ORDER_RELEASE);

    // [状態] - ピア 5 の値が 600、ピア 6 の値が自局の上限より大きい 9,000 の N:1 サーバーとする。
    // [状態] - 両方のピア宛てに、5,000 バイトのメッセージを登録する。
    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage 回数=2]
    addMessage(5000U, 0x10U, 5U);
    addMessage(5000U, 0x20U, 6U);

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    (void)runQueue();

    // Assert
    ASSERT_EQ(13U, packets.size());                // [確認_正常系] - ピア 5 宛てが 9 個、ピア 6 宛てが 4 個であること。
    EXPECT_EQ(600U, packets[0].payload_size);      // [確認_正常系] - ピア 5 には、600 の大きさで送ること。
    EXPECT_EQ(kOwnLimit, packets[9].payload_size); // [確認_正常系] - ピア 6 には、自局の上限の大きさで送ること。

    // [確認_正常系] - ピア 5 宛てが、元のメッセージに戻ること。
    EXPECT_EQ((std::vector<std::vector<uint8_t>>{messages[0]}), reassemble(5U));

    // [確認_正常系] - ピア 6 宛てが、元のメッセージに戻ること。
    EXPECT_EQ((std::vector<std::vector<uint8_t>>{messages[1]}), reassemble(6U));
}
// [サブ手順参照 名前=potrSendThreadSplitTest.TearDown]

// N:1 で、1 件の途中でピアが抑制に入った場合に、残りだけを保留し、解除後に続きを送って 1 回だけ完了することの確認
// [サブ手順参照 名前=potrSendThreadSplitTest.SetUp]
TEST_F(potrSendThreadSplitRuleTest, n1_rest_of_entry_is_deferred_when_suppressed)
{
    // Arrange
    use_type(POTR_TYPE_UNICAST_BIDIR_N1, POTR_SEND_BATCH_MAX_PACKETS);
    set_peer_limit(64U);
    cplat_atomic_store_i32(&ctx.flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELAXED);

    // [状態] - ピアの値が 64 で、送出上限を保持しているピアがある N:1 サーバーとする。
    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage 回数=3]
    addMessage(1394U, 0x10U, 5U); // [状態] - ピア 5 宛てに、1 件で 25 個に分かれるメッセージを登録する。
    addMessage(8U, 0x20U, 5U);    // [状態] - ピア 5 宛てに、短いメッセージを登録する。
    addMessage(8U, 0x30U, 6U);    // [状態] - ピア 6 宛てに、短いメッセージを登録する。
    int suppressed = 0;
    int deferred_sends = 0;

    // [状態] - ピア 5 は、suppressed が 1 の間は抑制中とし、それ以外は 10 個まで送れるものとする。
    ON_CALL(mock_porter, potr_internal_flow_control_peer_state(&ctx, _, _, _, _))
        .WillByDefault(
            [&](potr_context *, potr_peer_id id, cplat_monotonic_time, int *deferred, uint32_t *allowance)
            {
                *deferred = (id == 5U && peers[0].flow_deferred_entries > 0) ? 1 : 0;
                if (allowance != nullptr)
                {
                    *allowance = 10U;
                }
                return (id == 5U) ? suppressed : 0;
            });

    // [状態] - 1 回目のまとめ送りの後にピア 5 を抑制中とし、保留した残りを 3 個送った時点でも、もう一度抑制中とする。
    on_batch = [&](size_t n_batches)
    {
        if (n_batches == 1U || (n_batches > 2U && ++deferred_sends == 3))
        {
            suppressed = 1;
        }
    };
    on_idle = [&]() { suppressed = 0; }; // [状態] - 送信キューが空になった後の待ちで、抑制を解く。

    // [状態] - 保留したエントリがなくなった後の取り出しでは、停止を返す。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    (void)runQueue();

    // Assert
    ASSERT_LT(11U, packets.size()); // [確認_正常系] - まとめ送りの 10 個の後にも送ること。
    EXPECT_EQ(10U, batch_sizes[0]); // [確認_正常系] - 1 回目のまとめ送りが、送出できる数の 10 個であること。

    // [確認_正常系] - ピア 5 の抑制中に、ピア 6 宛てのメッセージを先に送ること。
    EXPECT_EQ(static_cast<potr_peer_id>(6U), packets[10].peer_id);

    // [確認_正常系] - ピア 5 宛ての 2 件が、登録した順に元のメッセージに戻ること。
    EXPECT_EQ((std::vector<std::vector<uint8_t>>{messages[0], messages[1]}), reassemble(5U));
    EXPECT_GE(64U, largest_payload()); // [確認_正常系] - 保留した残りも、相手の値を超えない大きさで送ること。

    // [確認_正常系] - 保留しなかったピア 6 宛ての 1 件だけを、キューの順序で完了させること。
    EXPECT_EQ((std::vector<int>{POTR_OK}), completions);

    // [確認_正常系] - 途中から保留した 1 件と、次の 1 件を、1 回ずつ成功として完了させること。
    EXPECT_EQ((std::vector<std::pair<uint64_t, int>>{{1U, POTR_OK}, {2U, POTR_OK}}), deferred_completions);
    EXPECT_EQ(0, peers[0].flow_deferred_entries); // [確認_正常系] - ピア 5 の保留の件数が 0 に戻ること。

    // [確認_正常系] - 保留の総数が 0 に戻ること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.flow_deferred_total, CPLAT_MEMORY_ORDER_ACQUIRE));
}
// [サブ手順参照 名前=potrSendThreadSplitTest.TearDown]

// N:1 で保留した断片を送るときも、余りに同じメッセージの続きを詰め、1 件に 1 回ずつ完了を記録することの確認
// [サブ手順参照 名前=potrSendThreadSplitTest.SetUp]
TEST_F(potrSendThreadSplitRuleTest, n1_deferred_fragments_fill_remainder)
{
    // Arrange
    use_type(POTR_TYPE_UNICAST_BIDIR_N1, POTR_SEND_BATCH_MAX_PACKETS);
    set_peer_limit(1276U);
    cplat_atomic_store_i32(&ctx.flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELAXED);
    int suppressed = 1;

    // [状態] - ピアの値が 1,276 で、ピア 5 が最初から抑制中の N:1 サーバーとする。
    ON_CALL(mock_porter, potr_internal_flow_control_peer_state(&ctx, _, _, _, _))
        .WillByDefault([&](potr_context *, potr_peer_id, cplat_monotonic_time, int *, uint32_t *)
                       { return suppressed; });

    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage 回数=2]
    addMessage(3000U, 0x10U, 5U);        // [状態] - ピア 5 宛てに、3 件の断片に分かれるメッセージを登録する。
    addMessage(8U, 0x20U, 5U);           // [状態] - ピア 5 宛てに、短いメッセージを登録する。
    on_idle = [&]() { suppressed = 0; }; // [状態] - すべてを保留した後の待ちで、抑制を解く。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    (void)runQueue();

    // Assert
    // [確認_正常系] - 1 件目の余りに 2 件目を、2 件目の余りに 3 件目を詰め、次のメッセージは別のパケットで送ること。
    EXPECT_EQ((std::vector<std::vector<std::pair<uint32_t, uint32_t>>>{
                  {{1270U, POTR_FLAG_MORE_FRAG}},
                  {{124U, kFragmentFlags}, {1140U, kFragmentFlags}},
                  {{254U, kFragmentFlags}, {212U, POTR_FLAG_CONTINUATION}},
                  {{8U, 0U}}}),
              layout());

    // [確認_正常系] - 4 件を、登録した順に 1 回ずつ成功として完了させること。
    EXPECT_EQ((std::vector<std::pair<uint64_t, int>>{{1U, POTR_OK}, {2U, POTR_OK}, {3U, POTR_OK}, {4U, POTR_OK}}),
              deferred_completions);
    EXPECT_EQ(0, peers[0].flow_deferred_entries); // [確認_正常系] - ピア 5 の保留の件数が 0 に戻ること。

    // [確認_正常系] - 保留の総数が 0 に戻ること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.flow_deferred_total, CPLAT_MEMORY_ORDER_ACQUIRE));
}
// [サブ手順参照 名前=potrSendThreadSplitTest.TearDown]

// N:1 で保留した断片の送信に失敗した場合に、同じパケットに詰めた断片と残りの断片を、1 回ずつ失敗とすることの確認
// [サブ手順参照 名前=potrSendThreadSplitTest.SetUp]
TEST_F(potrSendThreadSplitRuleTest, n1_deferred_failure_completes_packed_fragments_once)
{
    // Arrange
    use_type(POTR_TYPE_UNICAST_BIDIR_N1, POTR_SEND_BATCH_MAX_PACKETS);
    set_peer_limit(1276U);
    cplat_atomic_store_i32(&ctx.flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELAXED);
    int suppressed = 1;
    int selections = 0;

    // [状態] - ピアの値が 1,276 で、ピア 5 が最初から抑制中の N:1 サーバーとする。
    ON_CALL(mock_porter, potr_internal_flow_control_peer_state(&ctx, _, _, _, _))
        .WillByDefault([&](potr_context *, potr_peer_id, cplat_monotonic_time, int *, uint32_t *)
                       { return suppressed; });

    // [状態] - 2 個目のパケットだけ、送れる経路がないことを表す結果を返す。
    ON_CALL(mock_porter, potr_internal_path_group_select(&ctx, &peers[0], _))
        .WillByDefault(
            [&](potr_context *, potr_internal_peer_context *, potr_internal_path_group_result *selection)
            {
                *selection = {};
                selection->data_paths = 1U;
                selection->selected_paths = 1U;
                selection->disconnected = (++selections == 2) ? 1U : 0U;
                return POTR_OK;
            });

    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage 回数=2]
    addMessage(3000U, 0x10U, 5U);        // [状態] - ピア 5 宛てに、3 件の断片に分かれるメッセージを登録する。
    addMessage(8U, 0x20U, 5U);           // [状態] - ピア 5 宛てに、短いメッセージを登録する。
    on_idle = [&]() { suppressed = 0; }; // [状態] - すべてを保留した後の待ちで、抑制を解く。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    (void)runQueue();

    // Assert
    // [確認_異常系] - 失敗したパケットの 2 件と、残りの 1 件を失敗、次のメッセージを成功として、1 回ずつ記録すること。
    EXPECT_EQ(
        (std::vector<std::pair<uint64_t, int>>{
            {1U, POTR_ERR_DISCONNECTED}, {2U, POTR_ERR_DISCONNECTED}, {3U, POTR_ERR_DISCONNECTED}, {4U, POTR_OK}}),
        deferred_completions);

    // [確認_正常系] - 受信側の規則で復元すると、次のメッセージだけになること。
    EXPECT_EQ((std::vector<std::vector<uint8_t>>{messages[1]}), reassemble(5U));
    EXPECT_EQ(0, peers[0].flow_deferred_entries); // [確認_正常系] - ピア 5 の保留の件数が 0 に戻ること。
}
// [サブ手順参照 名前=potrSendThreadSplitTest.TearDown]

// N:1 で、保留した 1 件の途中でサービスが終了した場合に、その 1 件を中止として 1 回だけ完了することの確認
// [サブ手順参照 名前=potrSendThreadSplitTest.SetUp]
TEST_F(potrSendThreadSplitRuleTest, n1_service_stop_in_middle_of_deferred_entry_completes_once)
{
    // Arrange
    use_type(POTR_TYPE_UNICAST_BIDIR_N1, POTR_SEND_BATCH_MAX_PACKETS);
    set_peer_limit(64U);
    cplat_atomic_store_i32(&ctx.flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELAXED);
    int suppressed = 1;

    // [状態] - ピアの値が 64 で、ピア 5 が最初から抑制中の N:1 サーバーとする。
    ON_CALL(mock_porter, potr_internal_flow_control_peer_state(&ctx, _, _, _, _))
        .WillByDefault([&](potr_context *, potr_peer_id, cplat_monotonic_time, int *, uint32_t *)
                       { return suppressed; });

    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage]
    addMessage(1394U, 0x10U, 5U); // [状態] - ピア 5 宛てに、1 件で 25 個に分かれるメッセージを登録する。

    // [状態] - 保留した後の待ちで抑制を解き、2 個送った時点で再び抑制中とし、次の待ちで終了要求を出す。
    on_idle = [&]()
    {
        if (packets.empty())
        {
            suppressed = 0;
        }
        else
        {
            cplat_atomic_store_i32(&ctx.send_thread_running, 0, CPLAT_MEMORY_ORDER_RELEASE);
        }
    };
    on_batch = [&](size_t n_batches) { suppressed = (n_batches >= 2U) ? 1 : 0; };

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    (void)runQueue();

    // Assert
    EXPECT_EQ(2U, packets.size()); // [確認_正常系] - 再び抑制に入った後は、続きを送らないこと。

    // [確認_異常系] - 途中の 1 件を、中止として 1 回だけ完了させること。
    EXPECT_EQ((std::vector<std::pair<uint64_t, int>>{{1U, POTR_ERR_CANCELED}}), deferred_completions);
    EXPECT_TRUE(completions.empty()); // [確認_正常系] - キューの順序での完了を記録しないこと。
}
// [サブ手順参照 名前=potrSendThreadSplitTest.TearDown]

// N:1 で、1 件の途中までのまとめ送りに失敗した場合に、続きを送らず、その 1 件と残りの断片を 1 回ずつ失敗とすることの確認
// [サブ手順参照 名前=potrSendThreadSplitTest.SetUp]
TEST_F(potrSendThreadSplitRuleTest, n1_failure_before_end_of_entry_completes_once)
{
    // Arrange
    use_type(POTR_TYPE_UNICAST_BIDIR_N1, POTR_SEND_BATCH_MAX_PACKETS);
    set_peer_limit(64U); // [状態] - ピアの値が 64 の N:1 サーバーとする。
    potr_internal_path_group_result available = {};
    potr_internal_path_group_result disconnected = {};
    available.data_paths = 1U;
    available.selected_paths = 1U;
    disconnected.disconnected = 1U;

    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage 回数=2]
    addMessage(2000U, 0x10U, 5U); // [状態] - ピア 5 宛てに、2 件の断片に分かれるメッセージを登録する。
    addMessage(8U, 0x20U, 5U);    // [状態] - ピア 5 宛てに、短いメッセージを登録する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - potr_internal_path_group_select() が 2 回呼び出されること。(失敗の後に、同じメッセージの送信を試みないことの確認)
    // [Pre-Assert手順] - 1 件目の 25 個のうち 16 個を送る 1 回目だけ、送れる経路がないことを表す結果を返す。
    EXPECT_CALL(mock_porter, potr_internal_path_group_select(&ctx, &peers[0], _))
        .WillOnce(DoAll(SetArgPointee<2>(disconnected), Return(POTR_OK)))
        .WillOnce(DoAll(SetArgPointee<2>(available), Return(POTR_OK)));

    // Act
    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    (void)runQueue();

    // Assert
    // [確認_異常系] - 途中の 1 件と残りの 1 件を失敗、次のメッセージを成功として、1 回ずつ記録すること。
    EXPECT_EQ((std::vector<int>{POTR_ERR_DISCONNECTED, POTR_ERR_DISCONNECTED, POTR_OK}), completions);

    // [確認_正常系] - 受信側の規則で復元すると、次のメッセージだけになること。
    EXPECT_EQ((std::vector<std::vector<uint8_t>>{messages[1]}), reassemble(5U));
}
// [サブ手順参照 名前=potrSendThreadSplitTest.TearDown]

// N:1 で、1 件の途中でピアが切断された場合に、その 1 件と残りの断片を 1 回ずつ失敗とすることの確認
// [サブ手順参照 名前=potrSendThreadSplitTest.SetUp]
TEST_F(potrSendThreadSplitRuleTest, n1_disconnect_in_middle_of_entry_completes_once)
{
    // Arrange
    use_type(POTR_TYPE_UNICAST_BIDIR_N1, POTR_SEND_BATCH_MAX_PACKETS);
    set_peer_limit(64U); // [状態] - ピアの値が 64 の N:1 サーバーとする。

    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage 回数=2]
    addMessage(2000U, 0x10U, 5U);                  // [状態] - ピア 5 宛てに、2 件の断片に分かれるメッセージを登録する。
    addMessage(8U, 0x20U, 6U);                     // [状態] - ピア 6 宛てに、短いメッセージを登録する。
    on_batch = [this](size_t) { lost_peer = 5U; }; // [状態] - 1 回目のまとめ送りの後に、ピア 5 を切断する。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    (void)runQueue();

    // Assert
    EXPECT_EQ(17U, packets.size()); // [確認_異常系] - 切断の後は、ピア 6 宛ての 1 個だけを送ること。

    // [確認_異常系] - ピア 5 宛ての 2 件を切断による失敗、ピア 6 宛てを成功として、1 回ずつ記録すること。
    EXPECT_EQ((std::vector<int>{POTR_ERR_DISCONNECTED, POTR_ERR_DISCONNECTED, POTR_OK}), completions);
}
// [サブ手順参照 名前=potrSendThreadSplitTest.TearDown]

// GROUP で、1 件の途中で相手宛ての未送信の DATA を捨てた場合に、残りを送らず、その 1 件を 1 回だけ失敗とすることの確認
// [サブ手順参照 名前=potrSendThreadSplitTest.SetUp]
TEST_F(potrSendThreadSplitRuleTest, group_drop_in_middle_of_entry_completes_once)
{
    // Arrange
    use_type(POTR_TYPE_UNICAST_RAW_GROUP, POTR_SEND_BATCH_MAX_PACKETS);
    set_peer_limit(64U); // [状態] - 相手の値が 64 の unicast_raw_group とする。

    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage 回数=2]
    addMessage(2000U, 0x10U, 5U);      // [状態] - 相手 5 宛てに、2 件の断片に分かれるメッセージを登録する。
    addMessage(8U, 0x20U, 5U);         // [状態] - 相手 5 宛てに、短いメッセージを登録する。
    queue.back().peer_drop_epoch = 1U; // [状態] - 最後の 1 件だけを、捨てた後の世代 1 で登録した DATA とする。

    // [状態] - 1 回目のまとめ送りの後に、相手 5 宛ての未送信の DATA を捨て、世代を 1 に進める。
    on_batch = [this](size_t) { peers[0].send_drop_epoch = 1U; };

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    (void)runQueue();

    // Assert
    // [確認_異常系] - 捨てた 2 件を失敗、捨てた後に登録した 1 件を成功として、1 回ずつ記録すること。
    EXPECT_EQ((std::vector<int>{POTR_ERR_DISCONNECTED, POTR_ERR_DISCONNECTED, POTR_OK}), completions);

    // [確認_正常系] - 受信側の規則で復元すると、捨てた後に登録したメッセージだけになること。
    EXPECT_EQ((std::vector<std::vector<uint8_t>>{messages[1]}), reassemble(5U));
}
// [サブ手順参照 名前=potrSendThreadSplitTest.TearDown]

// TCP で、組み立てた後に値の小さい相手へ替わった場合に、大きすぎるパケットを書き込まず、切断として扱うことの確認
// [サブ手順参照 名前=potrSendThreadSplitTest.SetUp]
TEST_F(potrSendThreadSplitRuleTest, tcp_does_not_write_oversized_packet_to_replaced_peer)
{
    // Arrange
    use_type(POTR_TYPE_TCP, POTR_SEND_BATCH_MAX_PACKETS); // [状態] - 相手の値が分からない TCP の送信者とする。

    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage 回数=2]
    addMessage(1394U, 0x10U); // [状態] - 自局の上限ちょうどのメッセージを登録する。
    addMessage(1394U, 0x20U); // [状態] - 同じ長さのメッセージを、もう 1 件登録する。
    int selections = 0;

    // [状態] - 経路を選ぶ 1 回目の時点で、相手の値を 600 に替える。
    ON_CALL(mock_porter, potr_internal_path_group_select(&ctx, nullptr, _))
        .WillByDefault(
            [&](potr_context *, potr_internal_peer_context *, potr_internal_path_group_result *selection)
            {
                *selection = {};
                selection->data_paths = 1U;
                selection->selected_paths = 1U;
                if (++selections == 1)
                {
                    set_peer_limit(600U);
                }
                return POTR_OK;
            });
    ctx.send_batch_cap = 0U; // [状態] - 1 個ずつ送る構成とする。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    (void)runQueue();

    // Assert
    // [確認_異常系] - 替わる前に組み立てた 1 件を切断による失敗、次の 1 件を成功として記録すること。
    EXPECT_EQ((std::vector<int>{POTR_ERR_DISCONNECTED, POTR_OK}), completions);
    EXPECT_GE(600U, largest_payload()); // [確認_正常系] - 相手の値を超えるパケットを書き込まないこと。

    // [確認_正常系] - 受信側の規則で復元すると、次のメッセージだけになること。
    EXPECT_EQ((std::vector<std::vector<uint8_t>>{messages[1]}), reassemble(POTR_PEER_NA));
}
// [サブ手順参照 名前=potrSendThreadSplitTest.TearDown]

// TCP の経路の切り替えで、相手が受け取れない大きさの控えがある場合だけ、控えの送り直しをやめることの確認
// [サブ手順参照 名前=potrSendThreadSplitTest.SetUp]
TEST_F(potrSendThreadSplitRuleTest, tcp_replay_is_skipped_when_retained_data_exceeds_peer_limit)
{
    // Arrange
    use_type(POTR_TYPE_TCP, POTR_SEND_BATCH_MAX_PACKETS);
    ctx.path_group_state.resend_group = 1U;
    const std::vector<uint8_t> retained_small(100U, 0U);
    const std::vector<uint8_t> retained_large(600U, 0U);

    // [状態] - 平文が 100 バイトと 600 バイトの DATA を、控えに保持した TCP の送信者とする。
    ON_CALL(mock_porter, potr_internal_window_send_get(&ctx.send_window, _, _))
        .WillByDefault(
            [&](const potr_internal_window *, uint32_t seq, potr_packet *out)
            {
                const std::vector<uint8_t> &payload = (seq == 0U) ? retained_small : retained_large;
                const potr_internal_packet_session_hdr identity = {};
                return potr_internal_packet_build_packed(out, &identity, seq, payload.data(), payload.size(), 256U);
            });

    // [状態] - 経路の切り替えにより、控えの送り直しが必要な状態とする。
    ON_CALL(mock_porter, potr_internal_path_group_select(&ctx, nullptr, _))
        .WillByDefault(
            [](potr_context *, potr_internal_peer_context *, potr_internal_path_group_result *selection)
            {
                *selection = {};
                selection->data_paths = 1U;
                selection->selected_paths = 1U;
                selection->tcp_resend = 1U;
                selection->next_group = 1U;
                return POTR_OK;
            });

    // Pre-Assert

    // Act
    ctx.send_window.next_seq = 2U;
    set_peer_limit(600U);

    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage]
    addMessage(8U, 0x10U);

    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    (void)runQueue(); // [手順] - 控えがすべて収まる値 600 の相手へ、短いメッセージを送る。
    const size_t exact_packets = packets.size();
    const uint32_t exact_resend_group = ctx.path_group_state.resend_group;
    packets.clear();
    ctx.path_group_state.resend_group = 1U;
    ctx.send_window.next_seq = 2U;
    set_peer_limit(599U);

    // [サブ手順参照 名前=potrSendThreadSplitTest.addMessage]
    addMessage(8U, 0x20U);

    // [サブ手順参照 名前=potrSendThreadSplitTest.runQueue]
    (void)runQueue(); // [手順] - 控えの 1 個が 1 バイト超える値 599 の相手へ、短いメッセージを送る。
    const size_t over_packets = packets.size();

    // Assert
    EXPECT_EQ(3U, exact_packets);      // [確認_正常系] - 収まる場合は、控えの 2 個と新しい 1 個を送ること。
    EXPECT_EQ(0U, exact_resend_group); // [確認_正常系] - 送り直しの後は、送り直しの要求を消すこと。

    // [確認_正常系] - 収まらない控えがある場合は、控えを送らず、新しい 1 個だけを送ること。
    EXPECT_EQ(1U, over_packets);

    // [確認_正常系] - 控えを送らない場合も、送り直しの要求を消すこと。
    EXPECT_EQ(0U, static_cast<uint32_t>(ctx.path_group_state.resend_group));
    EXPECT_EQ((std::vector<int>{POTR_OK, POTR_OK}), completions); // [確認_正常系] - どちらの送信も成功すること。
}
// [サブ手順参照 名前=potrSendThreadSplitTest.TearDown]
