#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <cplat/crt/path.h>
#include <cplat/crt/stdio.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/porter_type.h>
#include <wrapmain.h>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace testing;

namespace
{

/* 対話コマンド 1 行と、その行を渡す直前に行う処理の組。 */
struct Step
{
    std::string command;
    std::function<void()> before;

    Step(const char *text) : command(text) {}
    Step(const char *text, std::function<void()> action) : command(text), before(std::move(action)) {}
};

/* サービスを開く呼び出し 1 回の引数。 */
struct OpenCall
{
    potr_role role;
    uint32_t member_id;
    size_t block_count;
    int is_all_blocked;
    int has_callback;
};

/* 送信の呼び出し 1 回の引数。 */
struct SendCall
{
    potr_peer_id peer_id;
    std::string data;
    int64_t flags;
};

/* 閉塞、解除、接続の呼び出し 1 回の引数。すべての相手は member_id を 0、アドレスの省略は空文字列で表す。 */
struct PeerCall
{
    std::string operation;
    uint64_t member_id;
    std::string address;
    size_t path_index;

    bool operator==(const PeerCall &other) const
    {
        return operation == other.operation && member_id == other.member_id && address == other.address &&
               path_index == other.path_index;
    }
};

PeerCall recordPeer(const char *operation, const potr_block_peer *peer, size_t path_index)
{
    PeerCall call = {operation, 0U, "", path_index};

    if (peer != POTR_BLOCK_ALL_PEERS)
    {
        call.member_id = peer->member_id;
        call.address = peer->address != nullptr ? peer->address : "";
    }

    return call;
}

/* burst のメッセージを作る。先頭の 8 バイトは識別子、続けて通し番号と総件数をリトル エンディアンで置く。 */
std::string burstMessage(uint32_t sequence, uint32_t total)
{
    std::string message = "PTBURST1";

    for (uint32_t value : {sequence, total})
    {
        for (int shift = 0; shift < 32; shift += 8)
        {
            message.push_back(static_cast<char>((value >> shift) & 0xFFU));
        }
    }

    message.resize(16U, '\0');

    return message;
}

class porterTestMemberCommandTest : public Test
{
  protected:
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    cplat_pinned_prompt *const screen = reinterpret_cast<cplat_pinned_prompt *>(0x2000);
    potr_context *const handle = reinterpret_cast<potr_context *>(0x4000);
    potr_type service_type = POTR_TYPE_UNICAST_RAW_GROUP;
    int send_result = POTR_OK;
    std::map<potr_peer_id, potr_peer_info> peers;
    std::set<uint32_t> fixed_members;
    std::vector<potr_send_result> send_results;
    potr_recv_fn callback = nullptr;
    std::vector<OpenCall> opens;
    std::vector<SendCall> sends;
    std::vector<PeerCall> peer_calls;
    std::mutex output_mutex;
    std::string output;
    std::string errors;

    // [サブ手順 名前=porterTestMemberCommandTest.SetUp]
    void SetUp() override
    {
        // [状態] - cplat_pinned_prompt_create() から screen を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_pinned_prompt_create(_)).WillByDefault(Return(screen));

        // [状態] - cplat_pinned_prompt_dispose() から戻るように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_pinned_prompt_dispose(_)).WillByDefault(Return());

        // [状態] - cplat_shutdown_request_register() から CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_shutdown_request_register(_, _)).WillByDefault(Return(CPLAT_OK));

        // [状態] - 表示する文字列を、出力先ごとに記録する。
        ON_CALL(mock_cplat, cplat_pinned_prompt_printf(_, _, _))
            .WillByDefault(
                [this](cplat_pinned_prompt *, cplat_pinned_prompt_channel channel, const char *text)
                {
                    std::lock_guard<std::mutex> guard(output_mutex);

                    (channel == CPLAT_PINNED_PROMPT_CHANNEL_STDERR ? errors : output) += text;
                    return 0;
                });

        // [状態] - サービスの種別として service_type を格納する。
        ON_CALL(mock_porter, potr_service_get_type(_, _, _))
            .WillByDefault(
                [this](const char *, int64_t, potr_type *type)
                {
                    *type = service_type;
                    return POTR_OK;
                });

        // [状態] - サービスを開く引数とコールバックを記録し、handle を渡す。
        ON_CALL(mock_porter, potr_service_open_from_config(_, _, _, _, _, _, _, _, _, _))
            .WillByDefault(
                [this](const char *, int64_t, potr_role role, uint32_t member_id, const char *const *, size_t,
                       const potr_block_entry *blocks, size_t block_count, potr_recv_fn received, potr_context **out)
                {
                    const int is_all_blocked = block_count == 1U && blocks[0].peer == POTR_BLOCK_ALL_PEERS &&
                                                       blocks[0].path_index == POTR_BLOCK_ALL_PATHS
                                                   ? 1
                                                   : 0;

                    opens.push_back({role, member_id, block_count, is_all_blocked, received != nullptr ? 1 : 0});
                    callback = received;
                    *out = handle;
                    return POTR_OK;
                });

        // [状態] - potr_service_close() から POTR_OK を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_service_close(_)).WillByDefault(Return(POTR_OK));

        // [状態] - 相手の情報を、peers の内容から返す。
        ON_CALL(mock_porter, potr_peer_get_info(_, _, _))
            .WillByDefault(
                [this](potr_context *, potr_peer_id peer_id, potr_peer_info *info)
                {
                    const auto found = peers.find(peer_id);

                    if (found == peers.end())
                    {
                        return static_cast<int>(POTR_ERR_NOT_FOUND);
                    }
                    *info = found->second;
                    return static_cast<int>(POTR_OK);
                });

        // [状態] - メンバー ID の検索を、固定の相手では成功、範囲のメンバー ID では引数の誤りとする。
        ON_CALL(mock_porter, potr_peer_find_by_member(_, _, _))
            .WillByDefault(
                [this](potr_context *, uint32_t member_id, potr_peer_id *peer_id)
                {
                    for (const auto &peer : peers)
                    {
                        if (peer.second.member_id == member_id)
                        {
                            *peer_id = peer.first;
                            return static_cast<int>(fixed_members.count(member_id) != 0U ? POTR_OK
                                                                                         : POTR_ERR_INVALID_ARGUMENT);
                        }
                    }
                    return static_cast<int>(POTR_ERR_NOT_FOUND);
                });

        // [状態] - 送信の引数を記録し、相手ごとの結果に send_results、戻り値に send_result を返す。
        ON_CALL(mock_porter, potr_service_send(_, _, _, _, _, _))
            .WillByDefault(
                [this](potr_context *, potr_peer_id peer_id, const void *data, size_t size, int flags,
                       potr_send_results *results)
                {
                    sends.push_back({peer_id, std::string(static_cast<const char *>(data), size), flags});
                    results->total = send_results.size();
                    for (size_t i = 0U; i < send_results.size() && i < results->capacity; i++)
                    {
                        results->items[i] = send_results[i];
                    }
                    return send_result;
                });

        // [状態] - 閉塞の対象を記録し、POTR_OK を返す。
        ON_CALL(mock_porter, potr_service_block(_, _, _))
            .WillByDefault(
                [this](potr_context *, const potr_block_peer *peer, size_t path_index)
                {
                    peer_calls.push_back(recordPeer("block", peer, path_index));
                    return POTR_OK;
                });

        // [状態] - 閉塞の解除の対象を記録し、POTR_OK を返す。
        ON_CALL(mock_porter, potr_service_unblock(_, _, _))
            .WillByDefault(
                [this](potr_context *, const potr_block_peer *peer, size_t path_index)
                {
                    peer_calls.push_back(recordPeer("unblock", peer, path_index));
                    return POTR_OK;
                });

        // [状態] - 接続の要求の対象を記録し、POTR_OK を返す。
        ON_CALL(mock_porter, potr_peer_connect(_, _))
            .WillByDefault(
                [this](potr_context *, const potr_block_peer *peer)
                {
                    peer_calls.push_back(recordPeer("connect", peer, 0U));
                    return POTR_OK;
                });

        // [状態] - 名簿の固定の相手として、メンバー 2 を peer_id 1、メンバー 4 を peer_id 2 で用意する。
        addPeer(1U, 2U, {"10.0.0.2"}, true);
        addPeer(2U, 4U, {"10.0.0.4", "10.0.1.4"}, true);
    }
    // [サブ手順終了]

    void addPeer(potr_peer_id peer_id, uint32_t member_id, const std::vector<std::string> &addresses, bool is_fixed)
    {
        potr_peer_info info = {};

        info.member_id = member_id;
        info.path_count = addresses.size();

        for (size_t i = 0U; i < addresses.size(); i++)
        {
            info.paths[i].path_index = i;
            (void)cplat_snprintf(info.paths[i].address, sizeof(info.paths[i].address), "%s", addresses[i].c_str());
        }

        peers[peer_id] = info;

        if (is_fixed)
        {
            fixed_members.insert(member_id);
        }
    }

    void notify(potr_peer_id peer_id, potr_event event)
    {
        callback(4001, peer_id, event, nullptr, 0U);
    }

    void receive(potr_peer_id peer_id, const std::string &data)
    {
        callback(4001, peer_id, POTR_EVENT_DATA, data.data(), data.size());
    }

    /* 指定した引数で main() を実行し、対話コマンドを順に渡す。最後の行の後は、入力の終わりとする。 */
    int runMain(const std::vector<std::string> &arguments, const std::vector<Step> &steps)
    {
        std::vector<std::string> texts = {"porter-test"};
        std::vector<char *> argv;
        std::vector<char> path(PLATFORM_LONG_PATH_UTF8_SIZE, '\0');
        FILE *input = cplat_fopen_temp("ptm", "w+b", path.data(), path.size(), nullptr);
        size_t next = 0U;

        if (input == nullptr)
        {
            ADD_FAILURE() << "入力用ファイルを開けませんでした。";
            return -1;
        }

        texts.insert(texts.end(), arguments.begin(), arguments.end());

        for (std::string &text : texts)
        {
            argv.push_back(&text[0]);
        }

        for (const Step &step : steps)
        {
            const std::string line = step.command + "\n";

            EXPECT_EQ(line.size(), fwrite(line.data(), 1U, line.size(), input));
        }

        rewind(input);
        ON_CALL(mock_cplat, cplat_pinned_prompt_readline_fmt_at(_, _, _, _, _, _))
            .WillByDefault(
                [&](cplat_pinned_prompt *, cplat_line_buffer *line, const char *, int, const char *, va_list)
                {
                    if (next < steps.size() && steps[next].before)
                    {
                        steps[next].before();
                    }
                    next++;
                    return cplat_line_buffer_read(line, input, 65536U, nullptr);
                });

        const int exit_code = __real_main(static_cast<int>(argv.size()), argv.data());

        fclose(input);
        (void)cplat_remove(path.data(), nullptr); // 後始末のため、戻り値は明示的に破棄する。

        return exit_code;
    }

    int runMember(const std::vector<Step> &steps)
    {
        return runMain({"--member-id", "1", "member", "group.json", "4001"}, steps);
    }
};

} // namespace

// --member-id が位置引数で開くサービスだけに効き、開き直しでは open の引数または名簿の判定を使うことの確認
TEST_F(porterTestMemberCommandTest, member_id_option_applies_only_to_positional_service)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberCommandTest.SetUp]

    // Pre-Assert
    // [Pre-Assert確認_正常系] - メンバー ID を省略した open だけで、名簿と自局のアドレスから 1 回判定すること。
    // [Pre-Assert手順] - 判定の結果として 3 を格納し、POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_member_id_resolve_from_config(StrEq("group.json"), 4001, _))
        .WillOnce(DoAll(SetArgPointee<2>(3U), Return(POTR_OK)));

    // Act
    // [手順] - --member-id 1 で開いた後、省略した open と、5 を指定した open で開き直す。
    const int actual = runMember({"close", "open member group.json 4001", "close", "open MEMBER group.json 4001 5"});

    // Assert
    EXPECT_EQ(EXIT_SUCCESS, actual);            // [確認_正常系] - main() の戻り値が EXIT_SUCCESS であること。
    ASSERT_EQ(3U, opens.size());                // [確認_正常系] - サービスを 3 回開くこと。
    EXPECT_EQ(POTR_ROLE_MEMBER, opens[0].role); // [確認_正常系] - 参加者の役割で開くこと。
    EXPECT_EQ(1, opens[0].has_callback);        // [確認_正常系] - 受信のコールバックを渡すこと。
    EXPECT_EQ(1U, opens[0].member_id);          // [確認_正常系] - 1 回目に、--member-id の値を渡すこと。
    EXPECT_EQ(3U, opens[1].member_id);          // [確認_正常系] - 2 回目に、判定した値を渡すこと。
    EXPECT_EQ(5U, opens[2].member_id);          // [確認_正常系] - 3 回目に、open の引数の値を渡すこと。
    EXPECT_EQ(0U, opens[0].block_count);        // [確認_正常系] - --block-all がない場合に、閉塞を渡さないこと。

    // [確認_正常系] - 開いた後に、自局のメンバー ID を表示すること。
    EXPECT_THAT(output, HasSubstr("参加者として開きました (自局のメンバー ID: 3)。"));
}

// member 以外の役割または位置引数の省略と組み合わせた --member-id と、範囲の外の値を、引数の誤りとすることの確認
TEST_F(porterTestMemberCommandTest, member_id_option_is_rejected_without_member_role)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberCommandTest.SetUp]

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 対話の画面を作成しないこと。
    EXPECT_CALL(mock_cplat, cplat_pinned_prompt_create(_)).Times(0);

    // Act
    testing::internal::CaptureStderr();

    // [手順] - sender と組み合わせて main() を実行する。
    const int actual_sender = runMain({"--member-id", "1", "sender", "group.json", "4001"}, {});
    const std::string sender_errors = testing::internal::GetCapturedStderr();
    testing::internal::CaptureStderr();
    const int actual_omitted = runMain({"--member-id", "1"}, {}); // [手順] - 位置引数を省略して main() を実行する。
    const std::string omitted_errors = testing::internal::GetCapturedStderr();
    testing::internal::CaptureStderr();

    // [手順] - --member-id に下限より小さい 0 を指定して main() を実行する。
    const int actual_zero = runMain({"--member-id", "0", "member", "group.json", "4001"}, {});
    const std::string zero_errors = testing::internal::GetCapturedStderr();

    // Assert
    EXPECT_EQ(EXIT_FAILURE, actual_sender);  // [確認_異常系] - sender との組み合わせで EXIT_FAILURE を返すこと。
    EXPECT_EQ(EXIT_FAILURE, actual_omitted); // [確認_異常系] - 位置引数の省略で EXIT_FAILURE を返すこと。
    EXPECT_EQ(EXIT_FAILURE, actual_zero);    // [確認_異常系] - 範囲の外の値で EXIT_FAILURE を返すこと。

    // [確認_異常系] - sender との組み合わせで、理由を標準エラー出力へ出すこと。
    EXPECT_THAT(sender_errors, HasSubstr("--member-id は、role に member を指定した場合だけ使えます。"));

    // [確認_異常系] - 位置引数の省略で、理由を標準エラー出力へ出すこと。
    EXPECT_THAT(omitted_errors, HasSubstr("--member-id は、role に member を指定した場合だけ使えます。"));

    // [確認_異常系] - 範囲の外の値で、範囲を標準エラー出力へ出すこと。
    EXPECT_THAT(zero_errors, HasSubstr("must be between 1 and 4294967295"));
}

// --block-all が、位置引数と open のどちらで開くサービスにも、役割によらず効くことの確認
TEST_F(porterTestMemberCommandTest, block_all_option_applies_to_every_opened_service)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberCommandTest.SetUp]
    // [状態] - 位置引数では片方向の種別、open では GROUP の種別のサービスを開くように、間で種別を変える。
    service_type = POTR_TYPE_UNICAST;

    // Pre-Assert

    // Act
    // [手順] - --block-all を付けて送信者で開き、閉じてから参加者で開き直す。
    const int actual =
        runMain({"--block-all", "sender", "group.json", "4001"},
                {"close", {"open member group.json 4001 1", [this] { service_type = POTR_TYPE_UNICAST_RAW_GROUP; }}});

    // Assert
    EXPECT_EQ(EXIT_SUCCESS, actual);       // [確認_正常系] - main() の戻り値が EXIT_SUCCESS であること。
    ASSERT_EQ(2U, opens.size());           // [確認_正常系] - サービスを 2 回開くこと。
    EXPECT_EQ(1, opens[0].is_all_blocked); // [確認_正常系] - 位置引数のサービスに、全体の閉塞を 1 件渡すこと。
    EXPECT_EQ(1, opens[1].is_all_blocked); // [確認_正常系] - open のサービスに、全体の閉塞を 1 件渡すこと。
    EXPECT_EQ(0U, opens[0].member_id);     // [確認_正常系] - 送信者では、メンバー ID に 0 を渡すこと。
}

// 参加者として開けない種別、メンバー ID を判定できない場合、誤ったメンバー ID で、サービスを開かないことの確認
TEST_F(porterTestMemberCommandTest, open_member_reports_reason_and_does_not_open)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberCommandTest.SetUp]
    // [状態] - サービスの種別を、最初は片方向の種別とする。
    service_type = POTR_TYPE_UNICAST;

    // Pre-Assert
    // [Pre-Assert確認_異常系] - GROUP の種別で省略した場合だけ、メンバー ID を判定すること。
    // [Pre-Assert手順] - potr_member_id_resolve_from_config() から POTR_ERR_NOT_FOUND を返す。
    EXPECT_CALL(mock_porter, potr_member_id_resolve_from_config(_, _, _)).WillOnce(Return(POTR_ERR_NOT_FOUND));

    // Act
    // [手順] - 片方向の種別、判定できない場合、メンバー ID が 0 と数値でない値の順に open する。
    const int actual =
        runMain({}, {"open member group.json 4001 1",
                     {"open member group.json 4001", [this] { service_type = POTR_TYPE_UNICAST_RAW_GROUP; }},
                     "open member group.json 4001 0",
                     "open member group.json 4001 x",
                     "peers"});

    // Assert
    EXPECT_EQ(EXIT_SUCCESS, actual); // [確認_異常系] - 対話を続け、main() の戻り値が EXIT_SUCCESS であること。
    EXPECT_TRUE(opens.empty());      // [確認_異常系] - サービスを開かないこと。

    // [確認_異常系] - 片方向の種別では、参加者の役割で開けないことを表示すること。
    EXPECT_THAT(errors, HasSubstr("エラー: サービス 4001 は、参加者の役割で開ける通信種別ではありません。"));

    // [確認_異常系] - 判定できない場合に、結果コードと指定の方法を表示すること。
    EXPECT_THAT(errors, HasSubstr("判定できませんでした (POTR_ERR_NOT_FOUND)。--member-id または open の <member_id>"));

    // [確認_異常系] - 誤ったメンバー ID で、範囲を表示すること。
    EXPECT_THAT(errors, HasSubstr("エラー: member_id は 1 から 4294967295 の整数で指定してください。"));

    // [確認_異常系] - サービスを開いていない間の peers を、エラーとすること。
    EXPECT_THAT(errors, HasSubstr("エラー: サービスが開いていません。"));
}

// 参加者の send で、送信先の指定が固定の相手、範囲の端局、全員に解決され、-c と順不同で受け付けられることの確認
TEST_F(porterTestMemberCommandTest, send_resolves_target_and_accepts_options_in_any_order)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberCommandTest.SetUp]
    // [状態] - 範囲の端局 7@10.0.0.70 を、peer_id 3 で認識した状態にする。
    addPeer(3U, 7U, {"10.0.0.70"}, false);

    // Pre-Assert

    // Act
    // [手順] - 省略、固定の相手、範囲の端局と -c の前後の順、同じ指定の繰り返しの順に送信する。
    const int actual = runMember({"send all", "send -t 4 fixed", "send -c --to 7@10.0.0.70 before",
                                  "send -t 7@10.0.0.70 --compress after", "send -t 2 -t 4 text", "send -to text"});

    // Assert
    EXPECT_EQ(EXIT_SUCCESS, actual);                   // [確認_正常系] - main() の戻り値が EXIT_SUCCESS であること。
    ASSERT_EQ(6U, sends.size());                       // [確認_正常系] - 6 回送信すること。
    EXPECT_EQ(POTR_PEER_ALL, sends[0].peer_id);        // [確認_正常系] - 省略した場合に、全員へ送信すること。
    EXPECT_EQ("all", sends[0].data);                   // [確認_正常系] - 本文をそのまま送信すること。
    EXPECT_EQ(2U, sends[1].peer_id);                   // [確認_正常系] - 固定の相手 4 の peer_id へ送信すること。
    EXPECT_EQ("fixed", sends[1].data);                 // [確認_正常系] - 送信先の指定を本文に含めないこと。
    EXPECT_EQ(3U, sends[2].peer_id);                   // [確認_正常系] - 範囲の端局の peer_id へ送信すること。
    EXPECT_EQ("before", sends[2].data);                // [確認_正常系] - 圧縮と送信先の指定を本文に含めないこと。
    EXPECT_NE(0, sends[2].flags & POTR_SEND_COMPRESS); // [確認_正常系] - 前に置いた圧縮の指定が効くこと。
    EXPECT_EQ(3U, sends[3].peer_id);   // [確認_正常系] - 送信先を先に書いた場合も、範囲の端局へ送信すること。
    EXPECT_EQ("after", sends[3].data); // [確認_正常系] - 送信先を先に書いた場合も、本文だけを送信すること。
    EXPECT_NE(0, sends[3].flags & POTR_SEND_COMPRESS); // [確認_正常系] - 後に置いた圧縮の指定が効くこと。
    EXPECT_EQ(1U, sends[4].peer_id);                   // [確認_正常系] - 最初の送信先の指定を使うこと。
    EXPECT_EQ("-t 4 text", sends[4].data);             // [確認_正常系] - 2 個目の送信先の指定を本文とすること。
    EXPECT_EQ(POTR_PEER_ALL, sends[5].peer_id); // [確認_正常系] - -t で始まる別の語を、送信先の指定としないこと。
    EXPECT_EQ("-to text", sends[5].data);       // [確認_正常系] - -t で始まる別の語を、本文とすること。
}

// 片方向の種別では、-t を送信先の指定とせず、相手ごとの結果と相手の表記を出さないことの確認
TEST_F(porterTestMemberCommandTest, one_way_role_keeps_existing_command_syntax_and_output)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberCommandTest.SetUp]
    // [状態] - 双方向の種別のサービスを、送信者の役割で開く。
    service_type = POTR_TYPE_UNICAST_BIDIR;

    // Pre-Assert

    // Act
    // [手順] - 接続と burst の受信を通知しながら、-t を付けた send と burst、peers を入力する。
    const int actual = runMain({"sender", "group.json", "4001"}, {"send -t 2 text",
                                                                  "burst -t 2 1 64",
                                                                  "burst 1 64",
                                                                  {"peers", [this]
                                                                   {
                                                                       notify(1U, POTR_EVENT_CONNECTED);
                                                                       receive(1U, burstMessage(0U, 1U));
                                                                       receive(1U, "hello");
                                                                   }}});

    // Assert
    EXPECT_EQ(EXIT_SUCCESS, actual);           // [確認_正常系] - main() の戻り値が EXIT_SUCCESS であること。
    ASSERT_EQ(2U, sends.size());               // [確認_正常系] - send と、-t のない burst だけが送信すること。
    EXPECT_EQ(POTR_PEER_NA, sends[0].peer_id); // [確認_正常系] - 送信先に POTR_PEER_NA を渡すこと。
    EXPECT_EQ("-t 2 text", sends[0].data);     // [確認_正常系] - -t を本文の一部とすること。
    EXPECT_EQ(POTR_PEER_NA, sends[1].peer_id); // [確認_正常系] - burst の送信先に POTR_PEER_NA を渡すこと。

    // [確認_正常系] - 接続の表示に、相手の表記を付けないこと。
    EXPECT_THAT(output, HasSubstr("[サービス 4001] 接続確立\n"));

    // [確認_正常系] - 受信の表示に、相手の表記を付けないこと。
    EXPECT_THAT(output, HasSubstr("[サービス 4001] 受信 (5 バイト): hello\n"));

    // [確認_正常系] - burst の集計の行が、件数だけで終わること。
    EXPECT_THAT(output, HasSubstr("BURST_RESULT received=1 expected=1 out_of_order=0\n"));
    EXPECT_THAT(output, Not(HasSubstr("BURST_SENT_PEER"))); // [確認_正常系] - 相手ごとの件数を表示しないこと。

    // [確認_異常系] - burst の -t を、書式の誤りとすること。
    EXPECT_THAT(errors, HasSubstr("-t と --to は参加者の役割だけで使えます。"));

    // [確認_異常系] - 参加者の役割以外の peers を、エラーとすること。
    EXPECT_THAT(errors, HasSubstr("エラー: peers は、参加者の役割で開いたサービスだけで使えます。"));
}

// 相手として解決できない指定では送信せず、理由を表示することの確認
TEST_F(porterTestMemberCommandTest, send_rejects_unresolved_target)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberCommandTest.SetUp]
    // [状態] - 範囲の端局 7@10.0.0.70 を、peer_id 3 で認識した状態にする。
    addPeer(3U, 7U, {"10.0.0.70"}, false);

    // Pre-Assert

    // Act
    // [手順] - 相手の省略、書式の誤り、名簿にないメンバー、範囲のメンバー ID だけの指定、認識していない端局の順に指定する。
    const int actual =
        runMember({"send -t", "send -t 0 x", "send -t * x", "send -t 2@x x", "send -t 9 x", "send -t 7 x",
                   "send -t 7@10.0.0.71 x", "send -t 2@10.0.0.2 x", "send -t 2", "burst -t 9 1 64"});

    // Assert
    EXPECT_EQ(EXIT_SUCCESS, actual); // [確認_異常系] - 対話を続け、main() の戻り値が EXIT_SUCCESS であること。
    EXPECT_TRUE(sends.empty());      // [確認_異常系] - 送信しないこと。

    // [確認_異常系] - 相手の省略を表示すること。
    EXPECT_THAT(errors, HasSubstr("エラー: -t または --to に相手を指定してください。"));

    // [確認_異常系] - 0、*、IPv4 でないアドレスを、書式の誤りとすること。
    EXPECT_THAT(errors, HasSubstr("エラー: 相手は <member_id> または <member_id>@<address> で指定してください。"));

    // [確認_異常系] - 名簿にないメンバーを、結果コードとともに表示すること。
    EXPECT_THAT(errors, HasSubstr("エラー: 相手 9 は、名簿の固定の相手ではありません (POTR_ERR_NOT_FOUND)。"));

    // [確認_異常系] - 範囲のメンバー ID だけの指定を、結果コードとともに表示すること。
    EXPECT_THAT(errors, HasSubstr("エラー: 相手 7 は、名簿の固定の相手ではありません (POTR_ERR_INVALID_ARGUMENT)。"));

    // [確認_異常系] - 認識していない端局を表示すること。
    EXPECT_THAT(errors, HasSubstr("エラー: 相手 7@10.0.0.71 を認識していません。"));

    // [確認_異常系] - アドレスを付けた固定の相手を、範囲の端局として扱わないこと。
    EXPECT_THAT(errors, HasSubstr("エラー: 相手 2@10.0.0.2 を認識していません。"));

    // [確認_異常系] - 本文の省略を表示すること。
    EXPECT_THAT(errors, HasSubstr("エラー: 送信内容を指定してください。"));
}

// 一部の相手への送信に失敗したときに、相手ごとの結果と、一覧に収まらない件数を表示することの確認
TEST_F(porterTestMemberCommandTest, send_shows_result_of_each_peer)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberCommandTest.SetUp]
    // [状態] - 固定の相手 2 は成功、固定の相手 4 は切断、一覧にない peer_id 9 は閉塞とし、全体の結果を一部の失敗とする。
    send_results = {{1U, POTR_OK, 0}, {2U, POTR_ERR_DISCONNECTED, 0}, {9U, POTR_ERR_BLOCKED, 0}};
    send_result = POTR_ERR_PARTIAL;

    // Pre-Assert

    // Act
    // [手順] - 全員へ送信し、続けて結果の件数を 100 件に増やして送信する。
    const int actual = runMember(
        {"send first", {"send second", [this] { send_results.resize(100U, potr_send_result{1U, POTR_OK, 0}); }}});

    // Assert
    EXPECT_EQ(EXIT_SUCCESS, actual); // [確認_正常系] - main() の戻り値が EXIT_SUCCESS であること。

    // [確認_異常系] - 一部の失敗を、標準エラー出力へ出すこと。
    EXPECT_THAT(errors, HasSubstr("エラー: 一部の相手への送信に失敗しました (POTR_ERR_PARTIAL)。"));

    // [確認_正常系] - 3 件の結果を、メンバー ID と peer_id を付けて順に表示すること。
    EXPECT_THAT(output, HasSubstr("  メンバー 2 peer_id=1: POTR_OK\n"
                                  "  メンバー 4 peer_id=2: POTR_ERR_DISCONNECTED\n"
                                  "  メンバー ? peer_id=9: POTR_ERR_BLOCKED\n"));

    // [確認_正常系] - 配列に収まらない件数を表示すること。
    EXPECT_THAT(output, AllOf(HasSubstr("  ほか "), HasSubstr(" 件の結果は表示できません。\n")));

    // [確認_異常系] - 送信に失敗した場合に、完了を表示しないこと。
    EXPECT_THAT(output, Not(HasSubstr("送信完了。")));
}

// 参加者の burst が、相手ごとの件数を表示し、一部の相手への失敗で打ち切ることの確認
TEST_F(porterTestMemberCommandTest, burst_counts_each_peer_and_stops_on_partial_failure)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberCommandTest.SetUp]
    // [状態] - 全員への送信は、2 件までは 2 台とも成功する。
    send_results = {{1U, POTR_OK, 0}, {2U, POTR_OK, 0}};
    size_t count = 0U;

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 5 件の burst を 3 件目で打ち切り、相手を選んだ 2 件の burst を続けて送ること。
    // [Pre-Assert手順] - 3 件目だけ、固定の相手 4 への送信を切断とし、全体の結果を一部の失敗とする。
    EXPECT_CALL(mock_porter, potr_service_send(handle, _, _, 64U, _, NotNull()))
        .Times(5)
        .WillRepeatedly(
            [&](potr_context *, potr_peer_id peer_id, const void *, size_t, int flags, potr_send_results *results)
            {
                const bool is_partial = count == 2U;

                sends.push_back({peer_id, "", flags});
                count++;
                if (peer_id != POTR_PEER_ALL)
                {
                    results->total = 1U;
                    results->items[0] = {peer_id, POTR_OK, 0};
                    return static_cast<int>(POTR_OK);
                }
                results->total = 2U;
                results->items[0] = {1U, POTR_OK, 0};
                results->items[1] = {2U, is_partial ? POTR_ERR_DISCONNECTED : POTR_OK, 0};
                return static_cast<int>(is_partial ? POTR_ERR_PARTIAL : POTR_OK);
            });

    // Act
    // [手順] - 全員への 5 件の burst と、-b と -t を順不同で付けた 2 件の burst を送る。
    const int actual = runMember({"burst 5 64", "burst -t 4 -b 2 64"});

    // Assert
    EXPECT_EQ(EXIT_SUCCESS, actual); // [確認_正常系] - main() の戻り値が EXIT_SUCCESS であること。

    // [確認_異常系] - 一部の失敗の結果コードで打ち切ったことを表示すること。
    EXPECT_THAT(output, ContainsRegex("BURST_SENT sent=2 expected=5 .*result=error=-25"));

    // [確認_正常系] - 成功した相手の件数を表示すること。
    EXPECT_THAT(output, HasSubstr("BURST_SENT_PEER member=2 peer_id=1 sent=3 failed=0 last_error=0\n"));

    // [確認_異常系] - 失敗した相手の件数と、最後の結果コードを表示すること。
    EXPECT_THAT(output, HasSubstr("BURST_SENT_PEER member=4 peer_id=2 sent=2 failed=1 last_error=-20\n"));

    // [確認_正常系] - 相手を選んだ burst の件数を表示すること。
    EXPECT_THAT(output, HasSubstr("BURST_SENT_PEER member=4 peer_id=2 sent=2 failed=0 last_error=0\n"));
    ASSERT_EQ(5U, sends.size());                       // [確認_正常系] - 5 回送信すること。
    EXPECT_EQ(2U, sends[4].peer_id);                   // [確認_正常系] - 選んだ相手の peer_id へ送信すること。
    EXPECT_NE(0, sends[4].flags & POTR_SEND_BLOCKING); // [確認_正常系] - -b の指定が効くこと。
}

// 接続、切断、受信の表示に相手の表記が付き、burst の集計が相手ごとに分かれることの確認
TEST_F(porterTestMemberCommandTest, events_and_burst_receipt_are_labeled_for_each_peer)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberCommandTest.SetUp]

    // Pre-Assert

    // Act
    // [手順] - 2 台からの burst を交互に通知し、範囲の端局の接続、受信、解放の後の切断を通知する。
    const int actual = runMember({{"peers",
                                   [this]
                                   {
                                       notify(1U, POTR_EVENT_CONNECTED);
                                       notify(2U, POTR_EVENT_CONNECTED);
                                       receive(1U, burstMessage(0U, 3U));
                                       receive(2U, burstMessage(0U, 2U));
                                       receive(1U, burstMessage(1U, 3U));
                                       receive(2U, burstMessage(1U, 2U));
                                       receive(1U, burstMessage(2U, 3U));
                                       notify(2U, POTR_EVENT_DISCONNECTED);
                                       addPeer(3U, 7U, {"10.0.0.70"}, false);
                                       notify(3U, POTR_EVENT_CONNECTED);
                                       receive(3U, "hello");
                                   }},
                                  {"peers", [this]
                                   {
                                       /* 範囲の端局の記録は、切断を通知する前に解放される。 */
                                       peers.erase(3U);
                                       notify(3U, POTR_EVENT_DISCONNECTED);
                                   }}});

    // Assert
    EXPECT_EQ(EXIT_SUCCESS, actual); // [確認_正常系] - main() の戻り値が EXIT_SUCCESS であること。

    // [確認_正常系] - 交互に届いた burst を、1 台目の相手だけで乱れなく集計すること。
    EXPECT_THAT(output, HasSubstr("BURST_RESULT received=3 expected=3 out_of_order=0 member=2 peer_id=1\n"));

    // [確認_正常系] - 交互に届いた burst を、2 台目の相手だけで乱れなく集計すること。
    EXPECT_THAT(output, HasSubstr("BURST_RESULT received=2 expected=2 out_of_order=0 member=4 peer_id=2\n"));

    // [確認_正常系] - 固定の相手の接続に、メンバー ID と peer_id を付けること。
    EXPECT_THAT(output, HasSubstr("[サービス 4001] [メンバー 2 peer_id=1] 接続確立\n"));

    // [確認_正常系] - 範囲の端局の受信に、アドレスを付けること。
    EXPECT_THAT(output, HasSubstr("[サービス 4001] [メンバー 7@10.0.0.70 peer_id=3] 受信 (5 バイト): hello\n"));

    // [確認_正常系] - 記録が解放された後の切断にも、認識したときの表記を付けること。
    EXPECT_THAT(output, HasSubstr("[サービス 4001] [メンバー 7@10.0.0.70 peer_id=3] 切断検知\n"));

    // [確認_正常系] - 1 回目の一覧に、接続の状態と、経路ごとのアドレスを表示すること。
    EXPECT_THAT(output, HasSubstr("相手の一覧 (3 件):\n"
                                  "  メンバー 2 peer_id=1 接続中 path[0]=10.0.0.2\n"
                                  "  メンバー 4 peer_id=2 切断 path[0]=10.0.0.4 path[1]=10.0.1.4\n"
                                  "  メンバー 7@10.0.0.70 peer_id=3 接続中 path[0]=10.0.0.70\n"));

    // [確認_正常系] - 2 回目の一覧に、解放された範囲の端局を切断と表示すること。
    EXPECT_THAT(output, HasSubstr("  メンバー 7@10.0.0.70 peer_id=3 切断 path[0]=10.0.0.70\n"));
}

// 範囲の端局が新しい peer_id で接続し直したときに、同じ端局の切断済みの記録だけを一覧から除くことの確認
TEST_F(porterTestMemberCommandTest, reconnected_station_replaces_only_its_own_disconnected_entry)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberCommandTest.SetUp]
    // [状態] - 同じメンバー ID の範囲の端局 2 台を、peer_id 3 と 4 で認識した状態にする。
    addPeer(3U, 7U, {"10.0.0.70"}, false);
    addPeer(4U, 7U, {"10.0.0.71"}, false);

    // Pre-Assert

    // Act
    // [手順] - 2 台の切断の後に、1 台目だけを peer_id 5 で接続し直し、その端局へ送信する。
    const int actual = runMember({{"peers",
                                   [this]
                                   {
                                       notify(3U, POTR_EVENT_CONNECTED);
                                       notify(4U, POTR_EVENT_CONNECTED);
                                       peers.erase(3U);
                                       peers.erase(4U);
                                       notify(3U, POTR_EVENT_DISCONNECTED);
                                       notify(4U, POTR_EVENT_DISCONNECTED);
                                       addPeer(5U, 7U, {"10.0.0.70"}, false);
                                       notify(5U, POTR_EVENT_CONNECTED);
                                   }},
                                  "send -t 7@10.0.0.70 text"});

    // Assert
    EXPECT_EQ(EXIT_SUCCESS, actual); // [確認_正常系] - main() の戻り値が EXIT_SUCCESS であること。

    // [確認_正常系] - 接続し直した端局は新しい peer_id だけで、もう 1 台は切断の記録のまま表示すること。
    EXPECT_THAT(output, HasSubstr("相手の一覧 (4 件):\n"
                                  "  メンバー 2 peer_id=1 切断 path[0]=10.0.0.2\n"
                                  "  メンバー 4 peer_id=2 切断 path[0]=10.0.0.4 path[1]=10.0.1.4\n"
                                  "  メンバー 7@10.0.0.71 peer_id=4 切断 path[0]=10.0.0.71\n"
                                  "  メンバー 7@10.0.0.70 peer_id=5 接続中 path[0]=10.0.0.70\n"));
    ASSERT_EQ(1U, sends.size());     // [確認_正常系] - 1 回送信すること。
    EXPECT_EQ(5U, sends[0].peer_id); // [確認_正常系] - 新しい peer_id へ送信すること。
}

// 最初に確保する件数を超える固定の相手を、すべて一覧に表示することの確認
TEST_F(porterTestMemberCommandTest, peers_lists_more_peers_than_initial_capacity)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberCommandTest.SetUp]
    // [状態] - 固定の相手を 40 台に増やす。
    for (uint32_t i = 3U; i <= 40U; i++)
    {
        addPeer(i, 100U + i, {"10.0.2." + std::to_string(i)}, true);
    }

    // Pre-Assert

    // Act
    const int actual = runMember({"peers"}); // [手順] - 相手の一覧を表示する。

    // Assert
    EXPECT_EQ(EXIT_SUCCESS, actual); // [確認_正常系] - main() の戻り値が EXIT_SUCCESS であること。
    EXPECT_THAT(output, HasSubstr("相手の一覧 (40 件):\n")); // [確認_正常系] - 件数が 40 であること。

    // [確認_正常系] - 最初の相手の行があること。
    EXPECT_THAT(output, HasSubstr("  メンバー 2 peer_id=1 切断 path[0]=10.0.0.2\n"));

    // [確認_正常系] - 最後の相手の行があること。
    EXPECT_THAT(output, HasSubstr("  メンバー 140 peer_id=40 切断 path[0]=10.0.2.40\n"));
}

// サービスを開く関数が戻る前に届いた通知にも、ハンドルを受け取った後の相手の表記が付くことの確認
TEST_F(porterTestMemberCommandTest, event_before_open_returns_waits_for_handle)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberCommandTest.SetUp]
    std::thread notifier;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - サービスを 1 回開くこと。
    // [Pre-Assert手順] - 別のスレッドで接続の通知を始めてから、開く関数を戻す。
    EXPECT_CALL(mock_porter, potr_service_open_from_config(_, _, _, _, _, _, _, _, _, _))
        .WillOnce(
            [&](const char *, int64_t, potr_role, uint32_t, const char *const *, size_t, const potr_block_entry *,
                size_t, potr_recv_fn received, potr_context **out)
            {
                callback = received;
                notifier = std::thread([this] { notify(1U, POTR_EVENT_CONNECTED); });
                /* 待たない実装では、この間にメンバー ID のない表示が出る。待つ実装の結果は、この時間に左右されない。 */
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                *out = handle;
                return POTR_OK;
            });

    // Act
    // [手順] - 通知が終わるまで待ってから、相手の一覧を表示する。
    const int actual = runMember({{"peers", [&] { notifier.join(); }}});

    // Assert
    EXPECT_EQ(EXIT_SUCCESS, actual); // [確認_正常系] - main() の戻り値が EXIT_SUCCESS であること。

    // [確認_正常系] - 開く途中の接続の表示に、メンバー ID を付けること。
    EXPECT_THAT(output, HasSubstr("[サービス 4001] [メンバー 2 peer_id=1] 接続確立\n"));

    // [確認_正常系] - 開く途中の接続が、一覧に表れること。
    EXPECT_THAT(output, HasSubstr("  メンバー 2 peer_id=1 接続中 path[0]=10.0.0.2\n"));
}

// サービスを開く処理が通知の完了を待ってから失敗する場合に、互いに待ち続けず、開けなかった理由を表示することの確認
TEST_F(porterTestMemberCommandTest, open_failure_does_not_deadlock_with_waiting_event)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberCommandTest.SetUp]

    // Pre-Assert
    // [Pre-Assert確認_異常系] - サービスを 1 回開くこと。
    // [Pre-Assert手順] - 別のスレッドの 2 件の通知の完了を待ってから、POTR_ERR_IO を返す。
    EXPECT_CALL(mock_porter, potr_service_open_from_config(_, _, _, _, _, _, _, _, _, _))
        .WillOnce(
            [&](const char *, int64_t, potr_role, uint32_t, const char *const *, size_t, const potr_block_entry *,
                size_t, potr_recv_fn received, potr_context **)
            {
                callback = received;
                std::thread notifier(
                    [this]
                    {
                        notify(1U, POTR_EVENT_CONNECTED);
                        notify(1U, POTR_EVENT_DISCONNECTED);
                    });
                notifier.join();
                return POTR_ERR_IO;
            });

    // Act
    const int actual = runMember({"peers"}); // [手順] - 参加者として開き、失敗の後に peers を入力する。

    // Assert
    EXPECT_EQ(EXIT_SUCCESS, actual); // [確認_異常系] - 対話を続け、main() の戻り値が EXIT_SUCCESS であること。

    // [確認_異常系] - メンバー ID を取得できない接続の表示に、? を付けること。
    EXPECT_THAT(output, HasSubstr("[サービス 4001] [メンバー ? peer_id=1] 接続確立\n"));

    // [確認_異常系] - 開けなかった理由を表示すること。
    EXPECT_THAT(errors, HasSubstr("エラー: サービス 4001 を開けませんでした (POTR_ERR_IO)。"));

    // [確認_異常系] - 失敗の後に、サービスが開いていないと扱うこと。
    EXPECT_THAT(errors, HasSubstr("エラー: サービスが開いていません。"));
}

// block、unblock、connect の対象の指定が、すべて、固定の相手、範囲の全局、範囲の端局、経路の番号に解決されることの確認
TEST_F(porterTestMemberCommandTest, block_and_connect_commands_pass_specified_target)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberCommandTest.SetUp]
    // [状態] - コマンドの順に、呼び出しの期待値を用意する。
    const std::vector<PeerCall> expected = {{"block", 0U, "", POTR_BLOCK_ALL_PATHS},
                                            {"block", 0U, "", 1U},
                                            {"block", 7U, "", POTR_BLOCK_ALL_PATHS},
                                            {"block", 7U, "10.0.0.70", 7U},
                                            {"unblock", 0U, "", POTR_BLOCK_ALL_PATHS},
                                            {"unblock", 2U, "", 0U},
                                            {"connect", 2U, "", 0U},
                                            {"connect", 7U, "10.0.0.70", 0U}};

    // Pre-Assert

    // Act
    // [手順] - 省略、* と経路、範囲の全局、範囲の端局と最大の経路の順に閉塞し、解除と接続の要求を続ける。
    const int actual = runMember({"block", "block * 1", "block 7", "block 7@10.0.0.70 7", "unblock * *", "unblock 2 0",
                                  "connect 2", "connect 7@10.0.0.70"});

    // Assert
    EXPECT_EQ(EXIT_SUCCESS, actual);     // [確認_正常系] - main() の戻り値が EXIT_SUCCESS であること。
    EXPECT_TRUE(expected == peer_calls); // [確認_正常系] - 8 回の呼び出しの対象が、指定と一致すること。

    // [確認_正常系] - 全体の閉塞の対象を * で表示すること。
    EXPECT_THAT(output, HasSubstr("閉塞を行いました (相手=* 経路=*)。\n"));

    // [確認_正常系] - 範囲の端局の閉塞の対象を、アドレスと経路の番号で表示すること。
    EXPECT_THAT(output, HasSubstr("閉塞を行いました (相手=7@10.0.0.70 経路=7)。\n"));

    // [確認_正常系] - 解除の対象を表示すること。
    EXPECT_THAT(output, HasSubstr("閉塞の解除を行いました (相手=2 経路=0)。\n"));
    EXPECT_THAT(output, HasSubstr("接続を求めました。\n")); // [確認_正常系] - 接続の要求の受け付けを表示すること。
}

// block、unblock、connect の書式の誤りでは porter を呼び出さず、porter の失敗は結果コードの名前で表示することの確認
TEST_F(porterTestMemberCommandTest, block_and_connect_commands_report_errors)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberCommandTest.SetUp]

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 書式の正しい 1 回だけ、閉塞すること。
    // [Pre-Assert手順] - potr_service_block() から POTR_ERR_UNSUPPORTED を返す。
    EXPECT_CALL(mock_porter, potr_service_block(handle, _, _)).WillOnce(Return(POTR_ERR_UNSUPPORTED));

    // [Pre-Assert確認_異常系] - 書式の正しい 1 回だけ、閉塞を解除すること。
    // [Pre-Assert手順] - potr_service_unblock() から POTR_ERR_NOT_FOUND を返す。
    EXPECT_CALL(mock_porter, potr_service_unblock(handle, _, _)).WillOnce(Return(POTR_ERR_NOT_FOUND));

    // [Pre-Assert確認_異常系] - 書式の正しい 1 回だけ、接続を求めること。
    // [Pre-Assert手順] - potr_peer_connect() から POTR_ERR_BLOCKED を返す。
    EXPECT_CALL(mock_porter, potr_peer_connect(handle, _)).WillOnce(Return(POTR_ERR_BLOCKED));

    // Act
    // [手順] - 余分な項目、相手の誤り、経路の範囲の外の値、相手の省略の後に、書式の正しいコマンドを入力する。
    const int actual = runMember({"block 2 0 x", "block x", "block 2 8", "block 2 -1", "unblock 0 0", "connect",
                                  "connect 2 0", "connect *", "block 2", "unblock 2", "connect 2"});

    // Assert
    EXPECT_EQ(EXIT_SUCCESS, actual); // [確認_異常系] - 対話を続け、main() の戻り値が EXIT_SUCCESS であること。

    // [確認_異常系] - 余分な項目を、書式の誤りとすること。
    EXPECT_THAT(errors, HasSubstr("エラー: 閉塞の対象は [<peer>] [<path>] で指定してください。"));

    // [確認_異常系] - 経路の番号の範囲を表示すること。
    EXPECT_THAT(errors, HasSubstr("エラー: 経路は 0 から 7 の整数、または * で指定してください。"));

    // [確認_異常系] - connect の書式の誤りを表示すること。
    EXPECT_THAT(errors, HasSubstr("エラー: connect <peer> を指定してください。"));

    // [確認_異常系] - 閉塞の失敗を、結果コードの名前で表示すること。
    EXPECT_THAT(errors, HasSubstr("エラー: 閉塞に失敗しました (POTR_ERR_UNSUPPORTED)。"));

    // [確認_異常系] - 解除の失敗を、結果コードの名前で表示すること。
    EXPECT_THAT(errors, HasSubstr("エラー: 閉塞の解除に失敗しました (POTR_ERR_NOT_FOUND)。"));

    // [確認_異常系] - 接続の要求の失敗を、結果コードの名前で表示すること。
    EXPECT_THAT(errors, HasSubstr("エラー: 接続の要求に失敗しました (POTR_ERR_BLOCKED)。"));
}

// blocks が閉塞の一覧を対象ごとに表示し、renew-key がグループ鍵の更新を求めることの確認
TEST_F(porterTestMemberCommandTest, blocks_and_renew_key_show_result)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberCommandTest.SetUp]
    // [状態] - 全体、範囲の全局、範囲の端局の経路 1 の、3 件の閉塞を用意する。
    potr_block_info all = {};
    potr_block_info range = {};
    potr_block_info station = {};
    all.path_index = POTR_BLOCK_ALL_PATHS;
    range.member_id = 7U;
    range.path_index = POTR_BLOCK_ALL_PATHS;
    station.member_id = 7U;
    station.path_index = 1U;
    (void)cplat_snprintf(station.address, sizeof(station.address), "%s", "10.0.0.70");
    std::vector<potr_block_info> blocks = {all, range, station};

    // [状態] - 閉塞の一覧の取得で、配列に収まる件数を格納し、全体の件数を渡す。
    ON_CALL(mock_porter, potr_service_get_blocks(_, _, _, _))
        .WillByDefault(
            [&](potr_context *, potr_block_info *items, size_t capacity, size_t *total)
            {
                for (size_t i = 0U; i < blocks.size() && i < capacity; i++)
                {
                    items[i] = blocks[i];
                }
                *total = blocks.size();
                return POTR_OK;
            });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - グループ鍵の更新を 2 回求めること。
    // [Pre-Assert手順] - 1 回目は POTR_OK、2 回目は POTR_ERR_UNSUPPORTED を返す。
    EXPECT_CALL(mock_porter, potr_service_renew_group_key(handle))
        .WillOnce(Return(POTR_OK))
        .WillOnce(Return(POTR_ERR_UNSUPPORTED));

    // Act
    // [手順] - 3 件の一覧、グループ鍵の更新を 2 回、0 件の一覧の順に入力する。
    const int actual = runMember({"blocks", "renew-key", "renew-key", {"blocks", [&] { blocks.clear(); }}});

    // Assert
    EXPECT_EQ(EXIT_SUCCESS, actual); // [確認_正常系] - main() の戻り値が EXIT_SUCCESS であること。

    // [確認_正常系] - 3 件の閉塞を、対象ごとに表示すること。
    EXPECT_THAT(output, HasSubstr("閉塞の一覧 (3 件):\n"
                                  "  相手=* 経路=*\n"
                                  "  相手=7 経路=*\n"
                                  "  相手=7@10.0.0.70 経路=1\n"));
    EXPECT_THAT(output, HasSubstr("閉塞の一覧 (0 件):\n")); // [確認_正常系] - 閉塞がない場合に 0 件と表示すること。

    // [確認_正常系] - グループ鍵の更新の受け付けを表示すること。
    EXPECT_THAT(output, HasSubstr("グループ鍵を替える処理を始めました。\n"));

    // [確認_異常系] - グループ鍵の更新の失敗を、結果コードの名前で表示すること。
    EXPECT_THAT(errors, HasSubstr("エラー: グループ鍵の更新に失敗しました (POTR_ERR_UNSUPPORTED)。"));
}
