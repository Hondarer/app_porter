/**
 *******************************************************************************
 *  @file           unicastRawGroupKeyTest.cc
 *  @brief          unicast_raw_group の、鍵の世代と送出番号の一巡の境界、認証の失敗の計数、鍵の確立の拒否の結合テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/24
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include "unicast_raw_group_test_support.h"

#include <map>
#include <set>

namespace
{

/** 鍵の世代の境界の番号 (2^23 の倍数)。 */
constexpr uint64_t kGenerationBoundary = UINT64_C(5) << 23;

/** 送出番号の一巡の境界 (2^96) の上位 64 ビット。 */
constexpr uint64_t kWrapBoundaryHigh = UINT64_C(1) << 32;

/** 認証の方式です。 */
enum class KeyMode
{
    Plain, /**< 暗号化しない。 */
    Psk,   /**< 事前共有鍵方式。 */
    Cert   /**< 証明書方式。 */
};

/** またぐ境界、認証の方式、経路の数の組です。 */
struct BoundaryParam
{
    const char *name;
    KeyMode mode;
    int wraps; /**< 2^96 をまたぐなら 1、2^23 の倍数をまたぐなら 0。 */
    size_t path_count;
};

void PrintTo(const BoundaryParam &, std::ostream *);
void PrintTo(const BoundaryParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", mode: " << static_cast<int>(p.mode) << ", wraps: " << p.wraps
        << ", path_count: " << p.path_count;
}

/** 出力されたログのうち、文字列を含む行の数を数えます。 */
class LogCounter
{
  public:
    void install(Mock_cplat &mock)
    {
        ON_CALL(mock, cplat_tracer_writef_at(_, _, _, _))
            .WillByDefault(
                [this](cplat_tracer *, cplat_trace_level, const cplat_utc_time *, const char *text)
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    lines_.emplace_back(text);
                    return CPLAT_OK;
                });
    }
    size_t count(const std::string &text)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        size_t found = 0U;

        for (const std::string &line : lines_)
        {
            if (line.find(text) != std::string::npos)
            {
                found++;
            }
        }

        return found;
    }

  private:
    std::mutex mutex_;
    std::vector<std::string> lines_;
};

/** GROUP の証明書方式の仮の枠のうち、使用中の枠が持つ相手のセッションの識別子です。 */
std::vector<uint32_t> handshakeSessions(potr_context *handle)
{
    ContextAccess access(handle);
    std::vector<uint32_t> sessions;

    if (access.ctx == nullptr)
    {
        return sessions;
    }

    cplat_local_lock_lock(access.ctx->peers_mutex, cplat_timespan_infinity());
    cplat_local_lock_lock(access.ctx->certificate_mutex, cplat_timespan_infinity());

    for (int i = 0; i < access.ctx->max_peers; i++)
    {
        if (access.ctx->group_handshakes[i].active != 0)
        {
            sessions.push_back(access.ctx->group_handshakes[i].peer_session_id);
        }
    }

    cplat_local_lock_unlock(access.ctx->certificate_mutex);
    cplat_local_lock_unlock(access.ctx->peers_mutex);

    return sessions;
}

/** member_id の固定の相手の、証明書方式の受信の秘密に対する認証の失敗の数を変えます。 */
void setPeerAuthFailures(potr_context *handle, uint32_t member_id, uint64_t count)
{
    ContextAccess access(handle);

    if (access.ctx == nullptr)
    {
        return;
    }

    cplat_local_lock_lock(access.ctx->peers_mutex, cplat_timespan_infinity());
    cplat_local_lock_lock(access.ctx->certificate_mutex, cplat_timespan_infinity());

    for (int i = 0; i < access.ctx->max_peers; i++)
    {
        potr_internal_peer_context &peer = access.ctx->peers[i];
        if (peer.active != 0 && peer.member_id == member_id)
        {
            peer.certificate.auth_failures.count = count;
        }
    }

    cplat_local_lock_unlock(access.ctx->certificate_mutex);
    cplat_local_lock_unlock(access.ctx->peers_mutex);
}

/** 解放したセッションのすべての記録を、監視の期限が過ぎた状態にします。期限の長さだけ待つ代わりに使います。 */
void expireReleasedSessions(potr_context *handle)
{
    ContextAccess access(handle);

    if (access.ctx == nullptr)
    {
        return;
    }

    cplat_local_lock_lock(access.ctx->peers_mutex, cplat_timespan_infinity());

    for (int i = 0; i < access.ctx->max_peers; i++)
    {
        access.ctx->group_released[i].expire_at = access.ctx->group_released[i].created_at;
    }

    cplat_local_lock_unlock(access.ctx->peers_mutex);
}

} // namespace

class unicastRawGroupKeyTest : public unicastRawGroupTest
{
};

class unicastRawGroupKeyBoundaryTest : public unicastRawGroupTest, public WithParamInterface<BoundaryParam>
{
};

// AC-28: 鍵の世代と送出番号の一巡の境界をまたいで双方向に送受信しても、切断、peer_id、通番が変わらず、送出番号が重複しないことの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp 回数=PARAM]
TEST_P(unicastRawGroupKeyBoundaryTest, crossing_boundary_is_not_visible_to_application)
{
    // Arrange
    const BoundaryParam &param = GetParam();
    constexpr uint32_t kMessageCount = 10U;
    const std::pair<uint64_t, uint64_t> boundary = (param.wraps != 0)
                                                       ? std::make_pair(kWrapBoundaryHigh, UINT64_C(0))
                                                       : std::make_pair(UINT64_C(0), kGenerationBoundary);
    const std::pair<uint64_t, uint64_t> start = (param.wraps != 0)
                                                    ? std::make_pair(kWrapBoundaryHigh - 1U, UINT64_MAX - 2U)
                                                    : std::make_pair(UINT64_C(0), kGenerationBoundary - 3U);
    const potr_global_config g = makeGlobal(300, 20000, 100);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.12.1";

    if (param.path_count > 1U)
    {
        members[0].addr[1] = "127.0.13.1";
        members[1].addr[1] = "127.0.14.1";
    }

    potr_service_def defs[2] = {makeBaseGroupService(allocPort(), members, 2U), {}};
    defs[1] = defs[0];
    CertificateFiles files[2] = {CertificateFiles("server"), CertificateFiles("client")};

    for (size_t i = 0U; i < 2U; i++)
    {
        if (param.mode == KeyMode::Psk)
        {
            applyPsk(defs[i]);
        }
        else if (param.mode == KeyMode::Cert)
        {
            files[i].apply(defs[i]);
        }
    }

    SendRecorder sent;
    sent.install(mock_cplat); // [状態] - 局の送出を記録するようにする。
    potr_context *handles[2] = {};
    potr_peer_id peers_before[2] = {};
    potr_peer_id peers_after[2] = {};
    std::vector<std::string> expected[2];

    for (size_t i = 0U; i < 2U; i++)
    {
        // [状態] - param の認証の方式と経路の数で、固定のメンバー 1 と 2 のサービスを開く。
        // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&g, &defs[i], POTR_ROLE_MEMBER, static_cast<uint32_t>(i + 1U), nullptr, 0U,
                                             nullptr, 0U, kCallbacks[i], &handles[i], nullptr));
    }

    for (size_t i = 0U; i < 2U; i++)
    {
        // [状態確認] - すべての経路の POTR_EVENT_PATH_CONNECTED を待つ waitForEvent() の戻り値が true であること。
        ASSERT_TRUE(logs[i].waitForEvent(POTR_EVENT_PATH_CONNECTED, param.path_count, 20000));

        // [状態確認] - POTR_EVENT_CONNECTED を待つ waitForEvent() の戻り値が true であること。
        ASSERT_TRUE(logs[i].waitForEvent(POTR_EVENT_CONNECTED, 1U, 20000));

        // [状態確認] - logs[i].findFirstPeer() の戻り値が true であること。
        ASSERT_TRUE(logs[i].findFirstPeer(POTR_EVENT_CONNECTED, peers_before[i]));
    }

    std::vector<int> send_rets;

    // [状態] - i の局から相手へ 1 件を送り、相手に通知される列へ加えるラムダ sendOne() を用意する。
    const auto sendOne = [&](size_t i, const std::string &text)
    {
        send_rets.push_back(
            potr_service_send(handles[i], POTR_PEER_ALL, text.data(), text.size(), POTR_SEND_BLOCKING, nullptr));
        expected[1U - i].push_back(text);
    };
    for (size_t i = 0U; i < 2U; i++)
    {
        // 一巡の後の小さい番号と区別できるよう、一巡の前の番号を 1,000 以上にしておく。
        setNextCounter(handles[i], 0U, 1000U);
        sendOne(i, "first"); // [状態] - 双方から 1 件ずつ送り、受信の窓が動いている状態にする。

        // [状態確認] - "first" を待つ waitForData() の戻り値が true であること。
        ASSERT_TRUE(logs[1U - i].waitForData("first"));
    }

    // Pre-Assert

    // Act
    for (size_t i = 0U; i < 2U; i++)
    {
        setNextCounter(handles[i], start.first, start.second); // [手順] - 双方の送出番号を、境界の 3 個手前に進める。
    }

    for (uint32_t n = 0U; n < kMessageCount; n++)
    {
        for (size_t i = 0U; i < 2U; i++)
        {
            sendOne(i, "m" + std::to_string(n)); // [手順] - 双方から 10 件ずつ、交互に potr_service_send() を呼び出す。
        }
    }

    const std::string last = "m" + std::to_string(kMessageCount - 1U);
    const bool arrived = logs[0].waitForData(last) && logs[1].waitForData(last);
    const PeerState states[2] = {readPeerState(handles[0], 2U), readPeerState(handles[1], 1U)};
    std::set<std::pair<uint64_t, uint64_t>> numbers[2];
    size_t packet_counts[2] = {};
    bool has_before[2] = {};
    bool has_after[2] = {};

    for (size_t i = 0U; i < 2U; i++)
    {
        for (const SentPacket &packet : sent.from(static_cast<uint32_t>(i + 1U), POTR_FLAG_DATA | POTR_FLAG_PING))
        {
            // ヘッダーの番号は 96 ビットで折り返すため、一巡の後の番号は 0 から始まる小さい値になる。
            const std::pair<uint64_t, uint64_t> header = packet.counter();
            const std::pair<uint64_t, uint64_t> wire_boundary = {boundary.first & UINT32_MAX, boundary.second};
            has_before[i] = has_before[i] || header == start;
            if (has_before[i])
            {
                numbers[i].insert(header);
                packet_counts[i]++;
                has_after[i] = has_after[i] || header == wire_boundary;
            }
        }
    } // [手順] - 双方が、境界の 3 個手前から後に送出したパケットの、ヘッダーの送出番号を集める。

    // Assert
    // [確認_正常系 回数=PARAM] - send_rets の 22 件が、すべて POTR_OK であること。
    EXPECT_EQ(std::vector<int>(22U, POTR_OK), send_rets);
    EXPECT_TRUE(arrived); // [確認_正常系 回数=PARAM] - arrived が true であること。

    for (size_t i = 0U; i < 2U; i++)
    {
        // [確認_正常系 回数=PARAM*2] - 通知されたデータの列が、相手が送った順と一致すること。
        EXPECT_EQ(expected[i], logs[i].dataPayloads());

        // [確認_正常系 回数=PARAM*2] - POTR_EVENT_CONNECTED の件数が 1 であること。
        EXPECT_EQ(1U, logs[i].countEvent(POTR_EVENT_CONNECTED));

        // [確認_正常系 回数=PARAM*2] - POTR_EVENT_DISCONNECTED の件数が 0 であること。
        EXPECT_EQ(0U, logs[i].countEvent(POTR_EVENT_DISCONNECTED));

        // [確認_正常系 回数=PARAM*2] - POTR_EVENT_PATH_DISCONNECTED の件数が 0 であること。
        EXPECT_EQ(0U, logs[i].countEvent(POTR_EVENT_PATH_DISCONNECTED));

        // [確認_正常系 回数=PARAM*2] - 最後のデータの peer_id を探した logs[i].findLastPeer() の戻り値が true であること。
        EXPECT_TRUE(logs[i].findLastPeer(POTR_EVENT_DATA, peers_after[i]));

        // [確認_正常系 回数=PARAM*2] - peers_after[i] が peers_before[i] と一致すること。
        EXPECT_EQ(peers_before[i], peers_after[i]);

        // [確認_正常系 回数=PARAM*2] - 次に受け取る通番が 11 であること。(通番を引き継ぎ、受信の状態を作り直さないことの確認)
        EXPECT_EQ(kMessageCount + 1U, states[i].next_seq);

        // [確認_正常系 回数=PARAM*2] - 送出番号の種類の数が、送出したパケットの数と一致すること。(経路の複製も別の番号で送ることの確認)
        EXPECT_EQ(packet_counts[i], numbers[i].size());
        EXPECT_TRUE(has_before[i]); // [確認_正常系 回数=PARAM*2] - 境界の 3 個手前の番号で送出していること。
        EXPECT_TRUE(has_after[i]);  // [確認_正常系 回数=PARAM*2] - 境界の番号で送出していること。

        if (param.mode != KeyMode::Plain)
        {
            // [確認_正常系 回数=8*2] - 暗号化する場合は、受け取った最大の完全な番号の上位が、境界の上位と一致すること。
            EXPECT_EQ(boundary.first, states[i].window.highest.hi);

            // [確認_正常系 回数=8*2] - 暗号化する場合は、受け取った最大の完全な番号の下位が、境界の下位以上であること。
            EXPECT_LE(boundary.second, states[i].window.highest.lo);
        }
    }

    for (potr_context *handle : handles)
    {
        // [確認_正常系 回数=PARAM*2] - potr_service_close() の戻り値が POTR_OK であること。
        EXPECT_EQ(POTR_OK, potr_service_close(handle));
    }
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(
    Boundaries, unicastRawGroupKeyBoundaryTest,
    Values(BoundaryParam{"plain_generation", KeyMode::Plain, 0, 1U}, BoundaryParam{"plain_wrap", KeyMode::Plain, 1, 1U},
           BoundaryParam{"plain_wrap_two_paths", KeyMode::Plain, 1, 2U},
           BoundaryParam{"psk_generation", KeyMode::Psk, 0, 1U}, BoundaryParam{"psk_wrap", KeyMode::Psk, 1, 1U},
           BoundaryParam{"psk_generation_two_paths", KeyMode::Psk, 0, 2U},
           BoundaryParam{"psk_wrap_two_paths", KeyMode::Psk, 1, 2U},
           BoundaryParam{"cert_generation", KeyMode::Cert, 0, 1U}, BoundaryParam{"cert_wrap", KeyMode::Cert, 1, 1U},
           BoundaryParam{"cert_generation_two_paths", KeyMode::Cert, 0, 2U},
           BoundaryParam{"cert_wrap_two_paths", KeyMode::Cert, 1, 2U}),
    [](const TestParamInfo<BoundaryParam> &param_info) { return std::string(param_info.param.name); });

// AC-28: 一巡の前後で入れ替わったパケットを受け入れ、番号を書き換えたパケットと一巡の前のパケットの再送では、窓を変えずに破棄することの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupKeyTest, altered_and_replayed_packets_around_wrap_do_not_move_window)
{
    // Arrange
    const uint16_t port = allocPort();
    const potr_global_config g = makeGlobal(1000, 20000, 10000);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.2";
    potr_service_def s = makeBaseGroupService(port, members, 2U);
    applyPsk(s);
    potr_context *ha = nullptr;

    // [状態] - 欠番を待つ時間が 10 秒で、事前共有鍵で暗号化するメンバー 1 のサービスを開き、ha に保持する。
    // [状態確認] - メンバー 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender b;
    ASSERT_TRUE(b.open("127.0.0.2", port)); // [状態確認] - メンバー 2 の送信側の b.open() の戻り値が true であること。
    const auto build = [&](uint32_t seq, uint64_t hi, uint64_t lo, const std::string &text)
    {
        const std::vector<uint8_t> elem = buildPlainDataPayload(text);
        return buildPskPacket(s.encrypt_key, kServiceId, 1000, 0, 41U, seq, 0U, POTR_FLAG_DATA, 2U, 1U, hi, lo,
                              elem.data(), elem.size());
    };
    const auto send = [&](const std::vector<uint8_t> &packet)
    { b.sendTo("127.0.0.1", port, packet.data(), packet.size()); };

    // [状態] - 番号 5 のデータと、2^96 の 3 個手前、直前、ちょうど、次の番号のデータを用意する。
    const std::vector<uint8_t> early = build(0U, 0U, 5U, "early");
    const std::vector<uint8_t> before = build(1U, kWrapBoundaryHigh - 1U, UINT64_MAX - 2U, "before");
    const std::vector<uint8_t> last = build(2U, kWrapBoundaryHigh - 1U, UINT64_MAX, "last");
    const std::vector<uint8_t> wrapped = build(3U, kWrapBoundaryHigh, 0U, "wrapped");
    const std::vector<uint8_t> next = build(4U, kWrapBoundaryHigh, 1U, "next");

    // [状態] - "next" のヘッダーの番号を、別の世代と、別の一巡の値に書き換えたパケットを用意する。
    std::vector<uint8_t> other_generation = next;
    std::vector<uint8_t> other_cycle = next;
    writeBe64(other_generation.data() + 48, UINT64_C(3) << 23);
    writeBe32(other_cycle.data() + 44, UINT32_MAX);

    // Pre-Assert

    // Act
    // [手順] - 番号 5、一巡の 3 個手前、一巡の後、一巡の直前の順に入れ替えて送信する。
    send(early);
    send(before);
    send(wrapped);
    send(last);
    const bool crossed = logs[0].waitForData("wrapped");
    const PeerState state_before = readPeerState(ha, 2U);
    send(other_generation);
    send(other_cycle);
    send(early); // [手順] - 書き換えた 2 個と、一巡の前に採取した番号 5 と一巡の 3 個手前のパケットを再送する。
    send(before);

    // [手順] - 前のパケットの処理の終わりを、認証の失敗の数と、続けて送る同じ番号 5 のパケットで待つ。
    const auto failures = [&]
    {
        ContextAccess access(ha);
        return (access.ctx != nullptr) ? access.ctx->auth_failures.count : UINT64_C(0);
    };
    send(early);
    const bool processed = waitUntil([&] { return failures() == 4U; });
    const PeerState state_after = readPeerState(ha, 2U);
    send(next); // [手順] - 書き換えていない "next" を送信する。
    const bool resumed = logs[0].waitForData("next");

    // Assert
    EXPECT_TRUE(crossed); // [確認_正常系] - crossed が true であること。

    // [確認_正常系] - state_before.window.highest.hi が 2^32 であること。(一巡の後の番号を完全な番号に復元したことの確認)
    EXPECT_EQ(kWrapBoundaryHigh, state_before.window.highest.hi);
    EXPECT_EQ(0U, state_before.window.highest.lo); // [確認_正常系] - state_before.window.highest.lo が 0 であること。

    // [確認_異常系] - processed が true であること。(書き換えた 2 個と、番号 5 の再送 2 個だけが照合に失敗することの確認)
    EXPECT_TRUE(processed);

    // [確認_異常系] - 再送と書き換えの前後で、受け取った最大の番号と窓が変わらないこと。
    EXPECT_EQ(0, std::memcmp(&state_before.window, &state_after.window, sizeof(state_before.window)));
    EXPECT_TRUE(resumed); // [確認_正常系] - resumed が true であること。

    // [確認_正常系] - 通知の列が、切断を含まず、通番の順に 1 回ずつ渡した形であること。
    EXPECT_EQ("C early before last wrapped next", logs[0].sequence());

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-29: 事前共有鍵方式の認証の失敗を世代と送信者によらず合算し、基準に達したらすべての相手を切断して送受信を止め、開き直すと再開することの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupKeyTest, psk_failures_stop_whole_service_until_reopened)
{
    // Arrange
    LogCounter log;
    log.install(mock_cplat); // [状態] - ログの出力を記録するようにする。
    const uint16_t port = allocPort();
    const potr_global_config g = makeGlobal(1000, 20000, 50);
    potr_member_def members[3] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.2";
    members[2].member_id = 3U;
    members[2].addr[0] = "127.0.0.3";
    potr_service_def s = makeBaseGroupService(port, members, 3U);
    applyPsk(s);
    potr_context *ha = nullptr;

    // [状態] - 事前共有鍵で暗号化するメンバー 1 のサービスを開き、ha に保持する。
    // [状態確認] - メンバー 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender stations[2];

    // [状態確認] - メンバー 2 の送信側の stations[0].open() の戻り値が true であること。
    ASSERT_TRUE(stations[0].open("127.0.0.2", port));

    // [状態確認] - メンバー 3 の送信側の stations[1].open() の戻り値が true であること。
    ASSERT_TRUE(stations[1].open("127.0.0.3", port));
    const auto send = [&](uint32_t member_id, uint32_t session, uint32_t seq, uint64_t hi, uint64_t lo,
                          const std::string &text, bool is_bad)
    {
        const std::vector<uint8_t> elem = buildPlainDataPayload(text);
        const std::vector<uint8_t> packet =
            buildPskPacket(s.encrypt_key, kServiceId, 1000, 0, session, seq, 0U, POTR_FLAG_DATA, member_id, 1U, hi, lo,
                           elem.data(), elem.size(), is_bad);
        stations[member_id - 2U].sendTo("127.0.0.1", port, packet.data(), packet.size());
    }; // [状態] - 番号と、認証タグを壊すかどうかを指定して DATA を送信するラムダ send() を用意する。
    send(2U, 41U, 0U, 0U, 10U, "b0", false);
    send(3U, 42U, 0U, 0U, 10U, "c0", false); // [状態] - メンバー 2 と 3 が接続した状態にする。

    // [状態確認] - メンバー 2 と 3 の DATA を待つ logs[0].waitForData() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForData("b0") && logs[0].waitForData("c0"));
    potr_context *reopened = nullptr;

    // Pre-Assert

    // Act
    send(2U, 41U, 1U, 0U, 11U, "bad", true);
    send(2U, 41U, 1U, 0U, UINT64_C(1) << 23, "bad", true);
    send(3U, 42U, 1U, 0U, UINT64_C(7) << 23, "bad", true);
    send(3U, 43U, 1U, UINT32_MAX, UINT64_MAX, "bad", true);

    // [手順] - 世代と一巡、送信者、セッションが違う、認証タグの一致しない 4 個のパケットを送信する。
    std::vector<uint8_t> plain = buildPlainPacket(2U, 1000, 41U, 1U, 0U, POTR_FLAG_DATA, 12U, "plain");
    stations[0].sendTo("127.0.0.1", port, plain.data(), plain.size()); // [手順] - 暗号化していないパケットを送信する。
    send(2U, 41U, 0U, 0U, 10U, "b0", false); // [手順] - 窓で破棄される、受信済みの番号のパケットを再送する。
    send(2U, 41U, 1U, 0U, 13U, "b1", false); // [手順] - メンバー 2 の次の DATA を送信し、通知されるまで待機する。
    const bool arrived = logs[0].waitForData("b1");
    uint64_t counted = 0U;
    uint64_t threshold = 0U;

    {
        ContextAccess access(ha);
        ASSERT_NE(nullptr, access.ctx); // [状態確認] - access.ctx が nullptr 以外であること。
        counted = access.ctx->auth_failures.count;
        threshold = access.ctx->auth_failures.threshold;
        access.ctx->auth_failures.count = threshold - 1U; // [手順] - 失敗の数を、基準の直前に置く。
    }

    send(2U, 41U, 2U, 0U, 14U, "bad", true); // [手順] - 認証タグの一致しないパケットを 1 個送信する。

    // [手順] - 2 局の切断が通知されるまで待機する。
    const bool stopped = logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 2U, 10000);

    // [手順] - 全員へ potr_service_send() を呼び出す。
    const int stopped_ret = potr_service_send(ha, POTR_PEER_ALL, "x", 1U, POTR_SEND_BLOCKING, nullptr);
    send(3U, 42U, 1U, 0U, 15U, "c1", false);      // [手順] - 停止した後に、メンバー 3 の正しい DATA を送信する。
    const int close_ret = potr_service_close(ha); // [手順] - サービスを閉じて開き直す。

    // [状態確認] - 開き直した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[1],
                                         &reopened, nullptr));
    send(3U, 42U, 2U, 0U, 16U, "c2", false); // [手順] - 開き直した後に、メンバー 3 の DATA を送信する。
    const bool resumed = logs[1].waitForData("c2");

    // Assert
    EXPECT_TRUE(arrived); // [確認_正常系] - arrived が true であること。

    // [確認_正常系] - counted が 4 であること。(照合の失敗だけを 1 つの数へ合算し、形式の誤りと窓での破棄を数えないことの確認)
    EXPECT_EQ(4U, counted);

    // [確認_正常系] - threshold が 2^50 であること。(3 局を 4 に切り上げ、2^52 を割った値であることの確認)
    EXPECT_EQ(UINT64_C(1) << 50, threshold);
    EXPECT_TRUE(stopped); // [確認_異常系] - stopped が true であること。

    // [確認_異常系] - "authentication failures reached threshold" を含む log.count() の戻り値が 1 であること。
    EXPECT_EQ(1U, log.count("authentication failures reached threshold"));

    // [確認_異常系] - stopped_ret が POTR_ERR_DISCONNECTED であること。(受信を止めた後は、送信も受け付けないことの確認)
    EXPECT_EQ(POTR_ERR_DISCONNECTED, stopped_ret);
    EXPECT_EQ(POTR_OK, close_ret); // [確認_正常系] - close_ret が POTR_OK であること。

    // [確認_異常系] - 閉じるまでに通知されたデータが、"b0"、"c0"、"b1" だけであること。(停止の後の正しいパケットも受信しないことの確認)
    EXPECT_EQ(std::vector<std::string>({"b0", "c0", "b1"}), logs[0].dataPayloads());
    EXPECT_TRUE(resumed); // [確認_正常系] - resumed が true であること。

    // [確認_正常系] - reopened を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(reopened));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-29: 証明書方式で、ある相手への認証の失敗が基準に達してもほかの相手との通信を続け、鍵を確立し直した相手の失敗の数を 0 から数えることの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupKeyTest, cert_failures_stop_only_that_peer_until_new_handshake)
{
    // Arrange
    SendRecorder sent;
    sent.install(mock_cplat); // [状態] - 局の送出を記録するようにする。
    const uint16_t port = allocPort();
    const potr_global_config g = makeGlobal(200, 20000, 50);
    const char *const addresses[3] = {"127.0.11.1", "127.0.12.1", "127.0.13.1"};
    potr_member_def members[3] = {};
    CertificateFiles files[3] = {CertificateFiles("server"), CertificateFiles("client"), CertificateFiles("client")};
    potr_service_def defs[3] = {};
    potr_context *handles[3] = {};
    potr_peer_id b_id = POTR_PEER_NA;
    potr_peer_id c_id = POTR_PEER_NA;

    for (size_t i = 0U; i < 3U; i++)
    {
        members[i].member_id = static_cast<uint32_t>(i + 1U);
        members[i].addr[0] = addresses[i];
    }

    for (size_t i = 0U; i < 3U; i++)
    {
        defs[i] = makeBaseGroupService(port, members, 3U);
        files[i].apply(defs[i]);

        // [状態] - 証明書方式の固定のメンバー 1 から 3 のサービスを開く。
        // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&g, &defs[i], POTR_ROLE_MEMBER, static_cast<uint32_t>(i + 1U), nullptr, 0U,
                                             nullptr, 0U, kCallbacks[i], &handles[i], nullptr));
    }

    // [状態確認] - 3 局のそれぞれで 2 件の POTR_EVENT_CONNECTED を待つ waitForEvent() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForEvent(POTR_EVENT_CONNECTED, 2U, 20000) &&
                logs[1].waitForEvent(POTR_EVENT_CONNECTED, 2U, 20000) &&
                logs[2].waitForEvent(POTR_EVENT_CONNECTED, 2U, 20000));

    // [状態確認] - member_id 2 を指定した potr_peer_find_by_member() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_member(handles[0], 2U, &b_id));

    // [状態確認] - member_id 3 を指定した potr_peer_find_by_member() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_member(handles[0], 3U, &c_id));

    // [状態確認] - メンバー 2 から全員への potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_send(handles[1], POTR_PEER_ALL, "b0", 2U, POTR_SEND_BLOCKING, nullptr));

    // [状態確認] - "b0" を待つ logs[0].waitForData() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForData("b0"));
    cplat_ipv4_endpoint a_endpoint = {};

    // [状態確認] - makeEndpoint() の戻り値が true であること。
    ASSERT_TRUE(makeEndpoint(addresses[0], port, &a_endpoint));
    std::vector<uint8_t> forged;

    for (const SentPacket &packet : sent.from(2U, POTR_FLAG_DATA))
    {
        if (packet.destination == a_endpoint.address)
        {
            forged = packet.wire;
        }
    }

    ASSERT_FALSE(forged.empty()); // [状態確認] - メンバー 2 から 1 への DATA を採取できていること。
    forged.back() ^= 0xFFU;       // [状態] - 採取した DATA の認証タグを壊したパケットを用意する。
    RawUdpSender attacker;

    // [状態] - メンバー 2 と同じアドレスの、別のポートの送信側 attacker を用意する。
    // [状態確認] - attacker.open() の戻り値が true であること。
    ASSERT_TRUE(attacker.open(addresses[1], 0U));

    // Pre-Assert

    // Act
    // [手順] - 認証タグの一致しないパケットを 1 個送信し、数えられるまで待機する。
    attacker.sendTo(addresses[0], port, forged.data(), forged.size());
    const bool counted = waitUntil([&] { return readPeerState(handles[0], 2U).auth_failures == 1U; });
    const uint64_t other_failures = readPeerState(handles[0], 3U).auth_failures;

    // [手順] - メンバー 2 の失敗の数を基準の直前に置き、もう 1 個送信して、切断が通知されるまで待機する。
    setPeerAuthFailures(handles[0], 2U, (UINT64_C(1) << 52) - 1U);
    attacker.sendTo(addresses[0], port, forged.data(), forged.size());
    const bool stopped = logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 10000, b_id, true);

    // [手順] - メンバー 1 と 3 の間で、双方向に potr_service_send() を呼び出す。
    const int to_other = potr_service_send(handles[0], c_id, "to_c", 4U, POTR_SEND_BLOCKING, nullptr);
    (void)potr_service_send(handles[2], POTR_PEER_ALL, "from_c", 6U, POTR_SEND_BLOCKING, nullptr);
    const bool other_continues = logs[2].waitForData("to_c") && logs[0].waitForData("from_c");

    // [手順] - メンバー 1 が鍵を確立し直し、メンバー 2 との 2 件目の接続が通知されるまで待機する。
    const bool recovered = logs[0].waitForEvent(POTR_EVENT_CONNECTED, 2U, 20000, b_id, true);
    const PeerState state = readPeerState(handles[0], 2U);

    // [手順] - メンバー 1 と 2 の間で、双方向に、届くまで繰り返して potr_service_send() を呼び出す。
    bool both_ways = false;
    for (int i = 0; i < 100 && !both_ways; i++)
    {
        (void)potr_service_send(handles[0], b_id, "to_b", 4U, POTR_SEND_BLOCKING, nullptr);
        (void)potr_service_send(handles[1], POTR_PEER_ALL, "from_b", 6U, POTR_SEND_BLOCKING, nullptr);
        both_ways = logs[1].waitForData("to_b", 100) && logs[0].waitForData("from_b", 100);
    }

    // Assert
    EXPECT_TRUE(counted);          // [確認_正常系] - counted が true であること。
    EXPECT_EQ(0U, other_failures); // [確認_正常系] - other_failures が 0 であること。(相手ごとに数えることの確認)
    EXPECT_TRUE(stopped);          // [確認_異常系] - stopped が true であること。
    EXPECT_EQ(POTR_OK, to_other);  // [確認_正常系] - to_other が POTR_OK であること。
    EXPECT_TRUE(other_continues);  // [確認_正常系] - other_continues が true であること。

    // [確認_正常系] - メンバー 3 の POTR_EVENT_DISCONNECTED の件数が 0 であること。
    EXPECT_EQ(0U, logs[0].countEvent(POTR_EVENT_DISCONNECTED, c_id, true));
    EXPECT_TRUE(recovered);             // [確認_正常系] - recovered が true であること。
    EXPECT_EQ(1, state.established);    // [確認_正常系] - state.established が 1 であること。
    EXPECT_EQ(0U, state.auth_failures); // [確認_正常系] - state.auth_failures が 0 であること。
    EXPECT_EQ(b_id, state.peer_id);     // [確認_正常系] - state.peer_id が b_id と一致すること。
    EXPECT_TRUE(both_ways);             // [確認_正常系] - both_ways が true であること。

    for (potr_context *handle : handles)
    {
        // [確認_正常系 回数=3] - handle を指定した potr_service_close() の戻り値が POTR_OK であること。
        EXPECT_EQ(POTR_OK, potr_service_close(handle));
    }
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-18: FIN を受けた範囲の端局の、同じセッションの鍵の確立のパケットを、監視の期限の間は仮の枠を使わずに拒み、期限の後は受け入れることの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupKeyTest, handshake_of_finished_session_waits_for_timeout)
{
    // Arrange
    SendRecorder sent;
    sent.install(mock_cplat); // [状態] - 局の送出を記録するようにする。
    const uint16_t port = allocPort();
    const potr_global_config g = makeGlobal(200, 20000, 50);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[1].member_id = 10U;
    members[1].addr[0] = "127.0.12.0/24";
    CertificateFiles server("server");
    CertificateFiles client("client");
    potr_service_def fixed = makeBaseGroupService(port, members, 2U);
    potr_service_def range = fixed;
    server.apply(fixed);
    client.apply(range);
    potr_context *ha = nullptr;
    potr_context *hr = nullptr;

    // [状態] - 証明書方式の固定のメンバー 1 と範囲のメンバー 10 のサービスを開き、接続した状態にする。
    // [状態確認] - メンバー 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &fixed, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha,
                                         nullptr));

    // [状態確認] - メンバー 10 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &range, POTR_ROLE_MEMBER, 10U, nullptr, 0U, nullptr, 0U, kCallbacks[1],
                                         &hr, nullptr));

    // [状態確認] - POTR_EVENT_CONNECTED を待つ logs[0].waitForEvent() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForEvent(POTR_EVENT_CONNECTED, 1U, 20000));
    const std::vector<SentPacket> handshakes = sent.from(10U, POTR_FLAG_HANDSHAKE);
    ASSERT_FALSE(handshakes.empty()); // [状態確認] - 範囲の端局の鍵の確立のパケットを採取できていること。
    const std::vector<uint8_t> hello = handshakes.front().wire; // [状態] - 最初の ClientHello のパケットを採取する。
    const uint32_t finished_session = handshakes.front().sessionId();
    std::vector<uint8_t> newer_hello = hello;
    writeBe64(newer_hello.data() + 8, readBe(hello.data() + 8, 8U) + 1U);

    // [状態] - より新しいセッションを名乗る ClientHello を用意する。
    writeBe32(newer_hello.data() + 16, finished_session ^ 1U);

    // Pre-Assert

    // Act
    const int close_ret = potr_service_close(hr); // [手順] - 範囲の端局を閉じ、FIN による切断が通知されるまで待機する。

    // [確認_正常系] - POTR_EVENT_DISCONNECTED を待つ logs[0].waitForEvent() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 10000));
    RawUdpSender raw;

    // [状態確認] - 閉じた端局のアドレスとポートを使う raw.open() の戻り値が true であること。
    ASSERT_TRUE(raw.open("127.0.12.1", port));
    raw.sendTo("127.0.11.1", port, hello.data(), hello.size()); // [手順] - 閉じたセッションの ClientHello を送信する。

    // [手順] - より新しいセッションの ClientHello を送信し、その仮の枠が確保されるまで待機する。
    raw.sendTo("127.0.11.1", port, newer_hello.data(), newer_hello.size());
    std::vector<uint32_t> during;
    const bool newer_accepted = waitUntil(
        [&]
        {
            during = handshakeSessions(ha);
            return !during.empty();
        });

    // [手順] - 監視の期限が過ぎた状態にして、閉じたセッションの ClientHello を、仮の枠が確保されるまで送信する。
    expireReleasedSessions(ha);
    const bool accepted_later = waitUntil(
        [&]
        {
            const std::vector<uint32_t> sessions = handshakeSessions(ha);
            raw.sendTo("127.0.11.1", port, hello.data(), hello.size());
            return std::find(sessions.begin(), sessions.end(), finished_session) != sessions.end();
        });

    // Assert
    EXPECT_EQ(POTR_OK, close_ret); // [確認_正常系] - close_ret が POTR_OK であること。
    EXPECT_TRUE(newer_accepted);   // [確認_正常系] - newer_accepted が true であること。

    // [確認_異常系] - 使用中の仮の枠が、より新しいセッションの 1 つだけであること。(閉じたセッションに枠を使わないことの確認)
    EXPECT_EQ(std::vector<uint32_t>({finished_session ^ 1U}), during);
    EXPECT_TRUE(accepted_later); // [確認_正常系] - accepted_later が true であること。

    // [確認_正常系] - POTR_EVENT_CONNECTED の件数が 1 のままであること。(ClientHello だけでは接続を通知しないことの確認)
    EXPECT_EQ(1U, logs[0].countEvent(POTR_EVENT_CONNECTED));

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-18: CA で検証できない証明書の端局を相手にせず、相手の枠も使わせず、その間も検証できる端局とは鍵を確立することの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupKeyTest, untrusted_certificate_does_not_use_peer_slot)
{
    // Arrange
    LogCounter log;
    log.install(mock_cplat); // [状態] - ログの出力を記録するようにする。
    const uint16_t port = allocPort();
    const potr_global_config g = makeGlobal(100, 10000, 50);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[1].member_id = 10U;
    members[1].addr[0] = "127.0.12.0/23";
    CertificateFiles server("server");
    CertificateFiles foreign("foreign");
    CertificateFiles client("client");

    // [状態] - 固定のメンバー 1 と範囲のメンバー 10 を持ち、相手の数の上限が 2 の、証明書方式のサービス定義を用意する。
    potr_service_def fixed = makeBaseGroupService(port, members, 2U, 2U);
    potr_service_def untrusted = fixed;
    potr_service_def trusted = fixed;
    server.apply(fixed);
    foreign.apply(untrusted);
    client.apply(trusted);
    const char *bind_untrusted[1] = {"127.0.12.1"};
    const char *bind_trusted[1] = {"127.0.13.1"};
    potr_context *ha = nullptr;
    potr_context *hx = nullptr;
    potr_context *hy = nullptr;
    potr_peer_id found = POTR_PEER_NA;

    // [状態] - メンバー 1 のサービスを開き、ha に保持する。
    // [状態確認] - メンバー 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &fixed, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha,
                                         nullptr));

    // Pre-Assert

    // Act
    // [手順] - 別の CA が発行した証明書を持つ端局を開き、認証の失敗が 2 回記録されるまで待機する。
    // [状態確認] - 別の CA の証明書を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &untrusted, POTR_ROLE_MEMBER, 10U, bind_untrusted, 1U, nullptr, 0U,
                                         kCallbacks[1], &hx, nullptr));
    const bool failed = waitUntil([&] { return log.count("certificate: authentication failed") >= 2U; }, 20000);

    // [手順] - 接続できていない端局から全員へ potr_service_send() を呼び出す。
    const int untrusted_ret = potr_service_send(hx, POTR_PEER_ALL, "x", 1U, POTR_SEND_BLOCKING, nullptr);
    const int find_ret = potr_peer_find_by_address(ha, "127.0.12.1", &found);
    const PeerState state = readPeerState(ha, 10U);

    // [手順] - 正しい証明書を持つ端局を開き、接続が通知されるまで待機する。
    // [状態確認] - 正しい証明書を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &trusted, POTR_ROLE_MEMBER, 10U, bind_trusted, 1U, nullptr, 0U,
                                         kCallbacks[2], &hy, nullptr));
    const bool connected = logs[0].waitForEvent(POTR_EVENT_CONNECTED, 1U, 20000);
    const int trusted_ret = potr_peer_find_by_address(ha, "127.0.13.1", &found);

    // Assert
    EXPECT_TRUE(failed); // [確認_異常系] - failed が true であること。

    // [確認_異常系] - untrusted_ret が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, untrusted_ret);

    // [確認_異常系] - find_ret が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, find_ret);

    // [確認_異常系] - state.peer_id が POTR_PEER_NA であること。(相手の枠を使っていないことの確認)
    EXPECT_EQ(POTR_PEER_NA, state.peer_id);
    EXPECT_TRUE(connected);          // [確認_正常系] - connected が true であること。
    EXPECT_EQ(POTR_OK, trusted_ret); // [確認_正常系] - trusted_ret が POTR_OK であること。

    // [確認_異常系] - 検証できない端局に POTR_EVENT_CONNECTED が通知されないこと。
    EXPECT_EQ(0U, logs[1].countEvent(POTR_EVENT_CONNECTED));

    // [確認_正常系] - メンバー 1 の POTR_EVENT_CONNECTED の件数が 1 であること。
    EXPECT_EQ(1U, logs[0].countEvent(POTR_EVENT_CONNECTED));

    for (potr_context *handle : {hx, hy, ha})
    {
        // [確認_正常系 回数=3] - handle を指定した potr_service_close() の戻り値が POTR_OK であること。
        EXPECT_EQ(POTR_OK, potr_service_close(handle));
    }
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]
