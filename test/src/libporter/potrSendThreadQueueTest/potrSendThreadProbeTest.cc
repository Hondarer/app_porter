#include "potrSendThreadQueueFixture.h"

#include <ostream>
#include <string>
#include <vector>

using namespace testing;

namespace
{

/** DATA を送った後に起きることです。時刻は、DATA を送った時点からの経過です。 */
enum class ProbeScene
{
    kSilent,    /* 何も届かない */
    kResumed,   /* 問い合わせを止めた後の 1,550 ミリ秒の時点で、何か届く */
    kAnswered,  /* 問い合わせのたびに、1 ミリ秒後に、番号が進まない範囲の通知が届く */
    kConfirmed, /* 150 ミリ秒の時点で、すべて届いたことを確かめる */
    kMoreData,  /* 50 ミリ秒の時点で、次の DATA を送る */
    kBlocked,   /* 50 ミリ秒から 250 ミリ秒まで、サービスを閉塞する */
    kTrace      /* 50 ミリ秒の時点で次の DATA を登録し、通信記録による抑制が 350 ミリ秒まで続く */
};

struct ProbeParam
{
    const char *name;
    potr_type type;
    ProbeScene scene;
};

void PrintTo(const ProbeParam &, std::ostream *);
void PrintTo(const ProbeParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type);
}

/* first から step おきに、last までの時刻を並べる。 */
std::vector<int64_t> every(int64_t first, int64_t step, int64_t last)
{
    std::vector<int64_t> times;

    for (int64_t time_ms = first; time_ms <= last; time_ms += step)
    {
        times.push_back(time_ms);
    }

    return times;
}

} // namespace

/** 送信中の、届いたことを確かめる問い合わせを調べます。間隔は 100 ミリ秒、止めるまでの時間は 1 秒です。 */
class potrSendThreadProbeTest : public potrSendThreadQueueFixture
{
  protected:
    static constexpr int64_t kStartMs = 5000; /* DATA を送る時刻 */

    // [サブ手順 名前=potrSendThreadProbeTest.prepare_probe]
    void prepare_probe(potr_type type)
    {
        use_type(type); // [状態] - 通信種別を type とする。
        ctx_.flow_control_config.request_interval = cplat_timespan{0, 100 * kMs};
        ctx_.flow_control_config.request_lifetime = cplat_timespan{1, 0};
        is_confirmed_on_send_ = 0; // [状態] - 送った DATA が届いたことは、テストが知らせる。
        now_ns_ = kStartMs * kMs;
        note_packet(kStartMs - 2900); // [状態] - 相手からは、3 秒ごとの PING だけを、2.9 秒前に受けたものとする。

        // [状態] - 問い合わせを送った時刻を、DATA を送る時刻からの経過で残す。
        ON_CALL(mock_porter_, potr_internal_flow_control_send_query(_, _))
            .WillByDefault(
                [this](potr_context *, potr_internal_peer_context *peer)
                {
                    EXPECT_EQ(target(), peer); // 相手ごとに送る種別では、DATA を送った相手へ問い合わせること。
                    queries_.push_back(now_ns_ / kMs - kStartMs);
                    if (is_answered_)
                    {
                        at(now_ns_ + kMs,
                           [this]()
                           {
                               note_packet(now_ns_ / kMs);
                               potr_internal_optional_monotonic_time_set(&delivery()->notified_at, now());
                           });
                    }
                });
        push_data(); // [状態] - 1 個のパケットになるメッセージを、1 件登録する。
    }
    // [サブ手順終了]

    potr_internal_peer_context *target()
    {
        return (ctx_.is_multi_peer != 0) ? &peers_[0] : nullptr;
    }

    potr_internal_delivery *delivery()
    {
        return (ctx_.is_multi_peer != 0) ? &peers_[0].delivery : &ctx_.delivery;
    }

    cplat_monotonic_time now() const
    {
        return cplat_monotonic_time{now_ns_ / 1000000000, now_ns_ % 1000000000};
    }

    void push_data()
    {
        push_message(100U, (ctx_.is_multi_peer != 0) ? peers_[0].peer_id : static_cast<potr_peer_id>(POTR_PEER_NA));
    }

    /* 相手から最後にパケットを受けた時刻を、at_ms にする。 */
    void note_packet(int64_t at_ms)
    {
        const cplat_monotonic_time packet_at = {at_ms / 1000, (at_ms % 1000) * kMs};

        peers_[0].flow_last_packet_at = packet_at;
        EXPECT_EQ(CPLAT_OK, potr_internal_monotonic_atomic_time_store(&ctx_.flow_last_packet_at, packet_at));
    }

    /* DATA を送る時刻から after_ms の時点で、action を行う。 */
    void after(int64_t after_ms, std::function<void()> action)
    {
        at((kStartMs + after_ms) * kMs, std::move(action));
    }

    void stop_after(int64_t after_ms)
    {
        after(after_ms, [this]() { potr_internal_send_queue_abort(&ctx_.send_queue, POTR_ERR_CANCELED); });
    }

    bool is_within(int64_t first_ms, int64_t end_ms) const
    {
        return now_ns_ >= (kStartMs + first_ms) * kMs && now_ns_ < (kStartMs + end_ms) * kMs;
    }

    std::vector<int64_t> queries_; /* 問い合わせを送った時刻 [ms] */
    bool is_answered_ = false;     /* 問い合わせに、番号が進まない範囲の通知を返すか */
    bool pad_answered_[7] = {};    /* 明示的パディング */
};

class potrSendThreadProbeSceneTest : public potrSendThreadProbeTest, public WithParamInterface<ProbeParam>
{
  protected:
    /* 1.95 秒の時点までに、問い合わせを送るはずの時刻を返す。 */
    static std::vector<int64_t> expected_queries(ProbeScene scene)
    {
        std::vector<int64_t> times;

        switch (scene)
        {
        case ProbeScene::kSilent:
        case ProbeScene::kMoreData:
            return every(100, 100, 1000);
        case ProbeScene::kResumed:
            times = every(100, 100, 1000);
            for (int64_t time_ms : every(1600, 100, 1900))
            {
                times.push_back(time_ms);
            }

            return times;
        case ProbeScene::kAnswered:
            return every(100, 101, 1949);
        case ProbeScene::kConfirmed:
            return every(100, 100, 100);
        case ProbeScene::kBlocked:
            return every(300, 100, 1200);
        case ProbeScene::kTrace:
            return every(100, 100, 300);
        default:
            return times;
        }
    }
};

// 1 対 1 の種別で、送った DATA が届いたことを確かめるまで、一定の間隔で問い合わせることの確認
// 何も届かなければ止め、何か届けば再開する。DATA を続けて送っても、間隔を数え直さない。
// potr-req: id=POTR-DELIVERY-FUNC-020; uuid=0d15f044-4a27-4d1e-b35c-6916f8380497
TEST_P(potrSendThreadProbeSceneTest, queries_until_delivery_is_confirmed)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp 回数=PARAM]
    const ProbeParam &param = GetParam();
    const int64_t end_ms = (param.scene == ProbeScene::kTrace) ? 380 : 1950;
    prepare_probe(param.type); // [サブ手順参照 名前=potrSendThreadProbeTest.prepare_probe 回数=PARAM]

    // [状態] - param.scene に応じて、DATA を送った後に起きることを予約する。
    if (param.scene == ProbeScene::kResumed)
    {
        after(1550, [this]() { note_packet(kStartMs + 1550); });
    }

    if (param.scene == ProbeScene::kConfirmed)
    {
        after(150, [this]() { delivery()->confirmed_seq = 1U; });
    }

    if (param.scene == ProbeScene::kMoreData || param.scene == ProbeScene::kTrace)
    {
        after(50, [this]() { push_data(); });
    }

    is_answered_ = (param.scene == ProbeScene::kAnswered);

    // [状態] - potr_internal_block_is_service_blocked() から、閉塞の場面の 50 から 250 ミリ秒だけ 1 を返すように既定動作を設定する。
    ON_CALL(mock_porter_, potr_internal_block_is_service_blocked(_))
        .WillByDefault([this, &param](const potr_context *)
                       { return (param.scene == ProbeScene::kBlocked && is_within(50, 250)) ? 1 : 0; });

    // [状態] - potr_internal_trace_recorder_is_suppressing() から、通信記録の場面の 50 から 350 ミリ秒だけ 1 を返すように既定動作を設定する。
    ON_CALL(mock_porter_, potr_internal_trace_recorder_is_suppressing(_))
        .WillByDefault([this, &param](const potr_internal_trace_recorder *)
                       { return (param.scene == ProbeScene::kTrace && is_within(50, 350)) ? 1 : 0; });
    stop_after(end_ms); // [状態] - end_ms の時点で、送信スレッドを終わらせる。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread 回数=PARAM]
    runSendThread(); // [手順] - 送信スレッドを、end_ms の時点まで動かす。

    // Assert
    // [確認_正常系 回数=PARAM] - 問い合わせを送った時刻が、param.scene に応じた時刻と一致すること。
    EXPECT_EQ(expected_queries(param.scene), queries_);
}

INSTANTIATE_TEST_SUITE_P(Scenes, potrSendThreadProbeSceneTest,
                         Values(ProbeParam{"unicast_silent", POTR_TYPE_UNICAST, ProbeScene::kSilent},
                                ProbeParam{"bidir_silent", POTR_TYPE_UNICAST_BIDIR, ProbeScene::kSilent},
                                ProbeParam{"n1_silent", POTR_TYPE_UNICAST_BIDIR_N1, ProbeScene::kSilent},
                                ProbeParam{"unicast_resumed", POTR_TYPE_UNICAST, ProbeScene::kResumed},
                                ProbeParam{"bidir_resumed", POTR_TYPE_UNICAST_BIDIR, ProbeScene::kResumed},
                                ProbeParam{"n1_resumed", POTR_TYPE_UNICAST_BIDIR_N1, ProbeScene::kResumed},
                                ProbeParam{"unicast_answered", POTR_TYPE_UNICAST, ProbeScene::kAnswered},
                                ProbeParam{"bidir_answered", POTR_TYPE_UNICAST_BIDIR, ProbeScene::kAnswered},
                                ProbeParam{"n1_answered", POTR_TYPE_UNICAST_BIDIR_N1, ProbeScene::kAnswered},
                                ProbeParam{"unicast_confirmed", POTR_TYPE_UNICAST, ProbeScene::kConfirmed},
                                ProbeParam{"bidir_confirmed", POTR_TYPE_UNICAST_BIDIR, ProbeScene::kConfirmed},
                                ProbeParam{"n1_confirmed", POTR_TYPE_UNICAST_BIDIR_N1, ProbeScene::kConfirmed},
                                ProbeParam{"unicast_more_data", POTR_TYPE_UNICAST, ProbeScene::kMoreData},
                                ProbeParam{"bidir_more_data", POTR_TYPE_UNICAST_BIDIR, ProbeScene::kMoreData},
                                ProbeParam{"n1_more_data", POTR_TYPE_UNICAST_BIDIR_N1, ProbeScene::kMoreData},
                                ProbeParam{"unicast_blocked", POTR_TYPE_UNICAST, ProbeScene::kBlocked},
                                ProbeParam{"bidir_blocked", POTR_TYPE_UNICAST_BIDIR, ProbeScene::kBlocked},
                                ProbeParam{"unicast_trace", POTR_TYPE_UNICAST, ProbeScene::kTrace},
                                ProbeParam{"bidir_trace", POTR_TYPE_UNICAST_BIDIR, ProbeScene::kTrace},
                                ProbeParam{"n1_trace", POTR_TYPE_UNICAST_BIDIR_N1, ProbeScene::kTrace}),
                         [](const TestParamInfo<ProbeParam> &param_info)
                         { return std::string(param_info.param.name); });

// 受信者がいなくなっても未達にしない multicast では、送信中に問い合わせないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-020; uuid=0d15f044-4a27-4d1e-b35c-6916f8380497
TEST_F(potrSendThreadProbeTest, multicast_does_not_query)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    prepare_probe(POTR_TYPE_MULTICAST); // [サブ手順参照 名前=potrSendThreadProbeTest.prepare_probe]
    stop_after(1950);                   // [状態] - 1.95 秒の時点で、送信スレッドを終わらせる。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、1.95 秒の時点まで動かす。

    // Assert
    EXPECT_EQ(1U, sent_.size());   // [確認_正常系] - DATA を 1 個送ること。
    EXPECT_TRUE(queries_.empty()); // [確認_正常系] - 問い合わせないこと。
}

// 閉じ始めた後は、閉じる処理が問い合わせるため、送信スレッドが問い合わせないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-020; uuid=0d15f044-4a27-4d1e-b35c-6916f8380497
TEST_F(potrSendThreadProbeTest, closing_service_does_not_query)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    prepare_probe(POTR_TYPE_UNICAST); // [サブ手順参照 名前=potrSendThreadProbeTest.prepare_probe]

    // [状態] - DATA を送った 50 ミリ秒後に、サービスを閉じ始める。
    after(50, [this]() { cplat_atomic_store_i32(&ctx_.close_requested, 1, CPLAT_MEMORY_ORDER_RELEASE); });
    stop_after(1950); // [状態] - 1.95 秒の時点で、送信スレッドを終わらせる。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、1.95 秒の時点まで動かす。

    // Assert
    EXPECT_EQ(1U, sent_.size());   // [確認_正常系] - DATA を 1 個送ること。
    EXPECT_TRUE(queries_.empty()); // [確認_正常系] - 問い合わせないこと。
}

class potrSendThreadUnconfirmedTest : public potrSendThreadProbeTest, public WithParamInterface<potr_type>
{
};

INSTANTIATE_TEST_SUITE_P(Types, potrSendThreadUnconfirmedTest,
                         Values(POTR_TYPE_UNICAST, POTR_TYPE_UNICAST_BIDIR, POTR_TYPE_UNICAST_BIDIR_N1));

// 未確認の DATA が通番の半周に達した時点で、一巡する前に未達を記録することの確認
TEST_P(potrSendThreadUnconfirmedTest, records_loss_at_half_sequence_space)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp 回数=PARAM]
    prepare_probe(GetParam()); // [サブ手順参照 名前=potrSendThreadProbeTest.prepare_probe 回数=PARAM]
    const potr_peer_id peer_id = (target() != nullptr) ? target()->peer_id : POTR_PEER_NA;
    delivery()->confirmed_seq = 0x80000002U; // [状態] - 通番 0 からあと 2 個送ると、未確認の数が半周に達する。
    after(50, [this]() { push_data(); });    // [状態] - 50 ミリ秒後に 2 個目を送る。
    stop_after(80);
    std::vector<uint32_t> reported;

    // [状態] - 未達を記録したときの次の通番を残す。
    ON_CALL(mock_porter_,
            potr_internal_report_undelivered(&ctx_, peer_id, POTR_UNDELIVERED_REASON_PEER_GONE, 0x80000002U, _))
        .WillByDefault([&reported](potr_context *, potr_peer_id, potr_internal_undelivered_reason, uint32_t,
                                   uint32_t next_seq) { reported.push_back(next_seq); });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread 回数=PARAM]
    runSendThread(); // [手順] - 確認の通知を受けないまま DATA を 2 個送る。

    // Assert
    EXPECT_EQ(2U, sent_.size()); // [確認_正常系 回数=PARAM] - DATA を 2 個送ること。

    // [確認_異常系 回数=PARAM] - 半周の直前は記録せず、半周に達した時点で未達を記録すること。
    EXPECT_EQ(std::vector<uint32_t>{2U}, reported);
}
