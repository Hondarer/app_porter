#include "potrSendThreadQueueFixture.h"

#include <ostream>
#include <string>
#include <tuple>
#include <vector>

using namespace testing;

namespace
{

/** 送出の失敗の扱いを確かめる通信種別です。 */
struct RefusalType
{
    const char *name;
    potr_type type;
    int is_raw; /* 再送をしない種別か */
};

void PrintTo(const RefusalType &, std::ostream *);
void PrintTo(const RefusalType &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", is_raw: " << p.is_raw;
}

} // namespace

/** メッセージごとに受け皿を登録し、送信スレッドが記録した結果を調べます。 */
class potrSendThreadRefusalTest : public potrSendThreadQueueFixture
{
  protected:
    static constexpr size_t kMaxMessages = 3U;

    /* n_fragments 個の断片に分けたメッセージを、ブロッキング送信と同じく、受け皿を登録してから、送信キューに登録する。 */
    void push_waited(size_t size, size_t n_fragments = 1U, potr_peer_id peer_id = POTR_PEER_NA)
    {
        ASSERT_LT(n_messages_, kMaxMessages);
        potr_internal_send_queue_waiter_begin(&ctx_.send_queue, &waiters_[n_messages_], n_fragments);
        n_messages_++;

        for (size_t i = 0U; i < n_fragments; i++)
        {
            uint32_t flags = 0U;

            if (i > 0U)
            {
                flags |= POTR_FLAG_CONTINUATION;
            }

            if (i + 1U < n_fragments)
            {
                flags |= POTR_FLAG_MORE_FRAG;
            }

            push_message(size, peer_id, flags);
        }
    }

    /* 登録したメッセージの結果を、登録した順に返す。受け皿の登録は外す。 */
    std::vector<int> message_results()
    {
        std::vector<int> results;

        for (size_t i = 0U; i < n_messages_; i++)
        {
            results.push_back(potr_internal_send_queue_waiter_end(&ctx_.send_queue, &waiters_[i]));
        }

        n_messages_ = 0U;

        return results;
    }

    potr_internal_send_waiter waiters_[kMaxMessages] = {}; /* メッセージごとの受け皿 */
    size_t n_messages_ = 0U;                               /* 登録したメッセージの数 */
};

class potrSendThreadRefusalTypeTest : public potrSendThreadRefusalTest,
                                      public WithParamInterface<std::tuple<RefusalType, uint32_t, int>>
{
};

// 再送をしない種別では、すべての経路で拒まれた場合だけ失敗を返し、再送をする種別では、拒まれても成功を返すことの確認
// potr-req: id=POTR-DELIVERY-FUNC-010; uuid=9c2e3912-5eb9-4657-989f-b3d5717f0f7d
// potr-req: id=POTR-TRANSPORT-FUNC-016; uuid=505b727f-7489-4fae-9560-9fef6931754f
TEST_P(potrSendThreadRefusalTypeTest, message_fails_only_if_refused_on_every_path)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp 回数=PARAM]
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread 回数=PARAM]
    const RefusalType &type = std::get<0>(GetParam());
    const uint32_t refused_paths = std::get<1>(GetParam());
    const int refused_result = std::get<2>(GetParam());
    use_type(type.type);
    use_paths(2); // [状態] - 通信種別を type.type とし、経路を 2 本にする。

    // [状態] - 番号のビットが refused_paths に立っている経路では、送出の結果を refused_result とする。
    send_result_ = [refused_paths, refused_result](const SentPacket &packet)
    { return (((refused_paths >> packet.path_idx) & 1U) != 0U) ? refused_result : static_cast<int>(POTR_OK); };

    // [状態] - 1 パケットに収まるメッセージを 1 件登録する。
    push_waited(100U, 1U, (ctx_.is_multi_peer != 0) ? peers_[0].peer_id : POTR_PEER_NA);
    std::vector<int> expected = {POTR_OK};

    if (type.is_raw != 0 && refused_paths == 3U)
    {
        expected = {POTR_ERR_IO};
    }

    // Pre-Assert

    // Act
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    EXPECT_EQ(2U, sent_.size()); // [確認_正常系] - 拒まれたかどうかによらず、2 つの経路へ 1 回ずつ送出を試みること。
    EXPECT_EQ(expected, message_results()); // [確認_正常系] - メッセージの結果が expected と一致すること。
}

INSTANTIATE_TEST_SUITE_P(
    Types, potrSendThreadRefusalTypeTest,
    Combine(Values(RefusalType{"unicast_raw", POTR_TYPE_UNICAST_RAW, 1},
                   RefusalType{"multicast_raw", POTR_TYPE_MULTICAST_RAW, 1},
                   RefusalType{"broadcast_raw", POTR_TYPE_BROADCAST_RAW, 1},
                   RefusalType{"unicast_raw_group", POTR_TYPE_UNICAST_RAW_GROUP, 1},
                   RefusalType{"unicast", POTR_TYPE_UNICAST, 0}, RefusalType{"multicast", POTR_TYPE_MULTICAST, 0},
                   RefusalType{"broadcast", POTR_TYPE_BROADCAST, 0},
                   RefusalType{"unicast_bidir", POTR_TYPE_UNICAST_BIDIR, 0},
                   RefusalType{"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 0}),
            Values(1U, 2U, 3U), Values(static_cast<int>(POTR_ERR_IO), static_cast<int>(POTR_ERR_TIMEOUT))),
    [](const TestParamInfo<potrSendThreadRefusalTypeTest::ParamType> &param_info)
    {
        const char *result = (std::get<2>(param_info.param) == POTR_ERR_TIMEOUT) ? "timeout" : "io";
        return std::string(std::get<0>(param_info.param).name) + "_paths_" +
               std::to_string(std::get<1>(param_info.param)) + "_" + result;
    });

// 一部の断片だけが全経路で拒まれたメッセージを失敗とし、残りの断片と、続くメッセージは送ることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-016; uuid=505b727f-7489-4fae-9560-9fef6931754f
TEST_F(potrSendThreadRefusalTest, refused_fragment_fails_only_its_message)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    use_type(POTR_TYPE_UNICAST_RAW);
    use_paths(2); // [状態] - 2 経路の unicast_raw とする。

    // [状態] - 通番 1 のパケットだけを、2 つの経路で拒む。
    send_result_ = [](const SentPacket &packet) { return (packet.seq == 1U) ? POTR_ERR_IO : POTR_OK; };

    // [状態] - 1 つの断片が 1 パケットを満たす、3 つの断片のメッセージと、1 つの断片のメッセージを登録する。
    push_waited(kMaxPayload - POTR_PAYLOAD_ELEM_HDR_SIZE, 3U);
    push_waited(kMaxPayload - POTR_PAYLOAD_ELEM_HDR_SIZE);

    // Pre-Assert

    // Act
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - 4 個のパケットを、2 つの経路へ、まとめて送ること。
    EXPECT_EQ((std::vector<uint32_t>{0U, 1U, 2U, 3U, 0U, 1U, 2U, 3U}), sent_seqs());

    // [確認_異常系] - 断片の 1 つが拒まれたメッセージは POTR_ERR_IO、続くメッセージは POTR_OK であること。
    EXPECT_EQ((std::vector<int>{POTR_ERR_IO, POTR_OK}), message_results());
}

// 断片ごとに違う経路で拒まれ、どの断片もどれかの経路で送れたメッセージは、成功とすることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-016; uuid=505b727f-7489-4fae-9560-9fef6931754f
TEST_F(potrSendThreadRefusalTest, fragments_refused_on_different_paths_succeed)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    use_type(POTR_TYPE_UNICAST_RAW);
    use_paths(2); // [状態] - 2 経路の unicast_raw とする。

    // [状態] - 通番 0 を経路 0 で、通番 1 を経路 1 で拒む。
    send_result_ = [](const SentPacket &packet)
    { return (packet.seq == static_cast<uint32_t>(packet.path_idx)) ? POTR_ERR_IO : POTR_OK; };
    push_waited(kMaxPayload - POTR_PAYLOAD_ELEM_HDR_SIZE, 2U); // [状態] - 2 つの断片のメッセージを登録する。

    // Pre-Assert

    // Act
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - メッセージの結果が POTR_OK であること。
    EXPECT_EQ((std::vector<int>{POTR_OK}), message_results());
}

// 1 個のパケットに詰めたメッセージは、そのパケットが拒まれるとすべて失敗とし、別のパケットのメッセージは成功とすることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-016; uuid=505b727f-7489-4fae-9560-9fef6931754f
TEST_F(potrSendThreadRefusalTest, messages_in_refused_packet_fail_together)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    use_type(POTR_TYPE_MULTICAST_RAW); // [状態] - 1 経路の multicast_raw とする。

    // [状態] - 通番 0 のパケットだけを拒む。
    send_result_ = [](const SentPacket &packet) { return (packet.seq == 0U) ? POTR_ERR_IO : POTR_OK; };
    push_waited(80U); // [状態] - 通番 0 のパケットに詰まる 2 件と、通番 1 のパケットになる 1 件を登録する。
    push_waited(80U);
    push_waited(80U);

    // Pre-Assert

    // Act
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    EXPECT_EQ((std::vector<uint32_t>{0U, 1U}), sent_seqs()); // [確認_正常系] - 2 個のパケットを送ること。

    // [確認_異常系] - 通番 0 に詰めた 2 件が POTR_ERR_IO、通番 1 の 1 件が POTR_OK であること。
    EXPECT_EQ((std::vector<int>{POTR_ERR_IO, POTR_ERR_IO, POTR_OK}), message_results());
}

class potrSendThreadRefusalSplitTest : public potrSendThreadRefusalTest,
                                       public WithParamInterface<std::tuple<potr_type, uint32_t>>
{
};

// 1 件のデータを、複数のパケットと、2 回のまとめ送りに分けた場合に、どのパケットが拒まれても、その 1 件だけを失敗とすることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-016; uuid=505b727f-7489-4fae-9560-9fef6931754f
TEST_P(potrSendThreadRefusalSplitTest, refused_part_fails_entry_split_across_batches)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp 回数=PARAM]
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread 回数=PARAM]
    const uint32_t refused_seq = std::get<1>(GetParam());
    use_type(std::get<0>(GetParam()));
    const potr_peer_id peer_id = (ctx_.is_multi_peer != 0) ? peers_[0].peer_id : POTR_PEER_NA;
    ctx_.send_batch_cap = 2U; // [状態] - 1 回にまとめて送るパケットを 2 個までとする。

    // [状態] - 1 パケットのペイロードを 100 バイトまでとし、194 バイトの 1 件を、3 個のパケットに分けさせる。
    cplat_atomic_store_u32(&ctx_.mtu_payload_limit, 100U, CPLAT_MEMORY_ORDER_RELEASE);

    // [状態] - 通番 refused_seq のパケットだけを拒む。
    send_result_ = [refused_seq](const SentPacket &packet)
    { return (packet.seq == refused_seq) ? POTR_ERR_IO : POTR_OK; };
    push_waited(194U, 1U, peer_id);
    push_waited(90U, 1U, peer_id); // [状態] - 194 バイトの 1 件と、4 個目のパケットになる 1 件を登録する。
    std::vector<int> expected = {POTR_ERR_IO, POTR_OK};

    if (refused_seq == 3U)
    {
        expected = {POTR_OK, POTR_ERR_IO};
    }

    // Pre-Assert

    // Act
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - 拒まれた後も、残りのパケットを送ること。
    EXPECT_EQ((std::vector<uint32_t>{0U, 1U, 2U, 3U}), sent_seqs());

    // [確認_正常系] - パケットを 2 個ずつ、2 回に分けて送ること。
    EXPECT_EQ((std::vector<size_t>{2U, 2U}), batches_);

    // [確認_異常系] - 拒まれたパケットに載せた 1 件だけが POTR_ERR_IO であること。
    EXPECT_EQ(expected, message_results());
}

INSTANTIATE_TEST_SUITE_P(Parts, potrSendThreadRefusalSplitTest,
                         Combine(Values(POTR_TYPE_UNICAST_RAW, POTR_TYPE_UNICAST_RAW_GROUP), Values(0U, 1U, 2U, 3U)));

// パッキングの待ち合わせで詰めたメッセージも、パケットが拒まれると、すべて失敗とすることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-016; uuid=505b727f-7489-4fae-9560-9fef6931754f
TEST_F(potrSendThreadRefusalTest, messages_packed_after_wait_fail_together)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    use_type(POTR_TYPE_BROADCAST_RAW);

    // [状態] - 30 ミリ秒のパッキングの待ち合わせを使う broadcast_raw とする。
    ctx_.service.pack_wait = potr_time_setting{cplat_timespan{0, 30 * kMs}, POTR_TIME_CONTROL_VALUE, 0U};
    send_result_ = [](const SentPacket &) { return POTR_ERR_IO; }; // [状態] - すべての送出を拒む。

    // [状態] - 1 個のパケットに詰まる 2 件を登録する。
    push_waited(50U);
    push_waited(50U);

    // Pre-Assert

    // Act
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    EXPECT_EQ(1U, sent_.size()); // [確認_正常系] - 2 件を 1 個のパケットで送ること。

    // [確認_異常系] - 2 件の結果が、どちらも POTR_ERR_IO であること。
    EXPECT_EQ((std::vector<int>{POTR_ERR_IO, POTR_ERR_IO}), message_results());
}

// GROUP では、拒まれた相手への 1 件だけを失敗とし、ほかの相手への送信は成功とすることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-016; uuid=505b727f-7489-4fae-9560-9fef6931754f
TEST_F(potrSendThreadRefusalTest, group_fails_only_for_refused_member)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    use_type(POTR_TYPE_UNICAST_RAW_GROUP);
    use_paths(2); // [状態] - 2 経路の unicast_raw_group とする。

    // [状態] - ピア 12 への送出を 2 つの経路で、ピア 13 への送出を経路 0 だけで拒む。
    send_result_ = [](const SentPacket &packet)
    { return (packet.peer_id == 12U || (packet.peer_id == 13U && packet.path_idx == 0)) ? POTR_ERR_IO : POTR_OK; };

    for (const potr_internal_peer_context &peer : peers_)
    {
        push_waited(100U, 1U, peer.peer_id); // [状態] - 3 つの相手あてに、1 件ずつ登録する。
    }

    // Pre-Assert

    // Act
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    EXPECT_EQ(6U, sent_.size()); // [確認_正常系] - 3 つの相手の 2 つの経路へ、1 回ずつ送出を試みること。

    // [確認_異常系] - ピア 12 への 1 件だけが POTR_ERR_IO であること。
    EXPECT_EQ((std::vector<int>{POTR_OK, POTR_ERR_IO, POTR_OK}), message_results());
}
