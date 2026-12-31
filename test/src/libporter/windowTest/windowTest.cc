#include <cplat/base/platform.h>

#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>
#include <porter/porter_type.h>
#include <porter/protocol/window.h>

#if defined(PLATFORM_LINUX)
    #include <arpa/inet.h>
#elif defined(PLATFORM_WINDOWS)
    #include <cplat/base/windows_sdk.h>
#endif /* PLATFORM_ */

#include <string.h>

#include <vector>

using namespace testing;

class windowTest : public Test
{
  protected:
    potr_internal_window win;
    potr_internal_packet_session_hdr requester = {}; /**< 再送を求める相手の識別子、および取り出した識別子。 */

    // [サブ手順 名前=windowTest.SetUp]
    void SetUp() override
    {
        memset(&win, 0, sizeof(win));
    }
    // [サブ手順終了]

    // [サブ手順 名前=windowTest.TearDown]
    void TearDown() override
    {
        potr_internal_window_dispose(&win);
    }
    // [サブ手順終了]

    /* 受信ウィンドウ用パケットを組み立てる (payload_size はホスト バイト オーダー) */
    static potr_packet make_recv_packet(uint32_t seq_num, const uint8_t *payload, uint16_t payload_size)
    {
        potr_packet pkt = {};

        pkt.seq_num = seq_num;
        pkt.payload = payload;
        pkt.payload_size = payload_size;
        return pkt;
    }

    /* 送信ウィンドウ用パケットを組み立てる (payload_size は NBO: potr_internal_packet_build_packed 相当) */
    static potr_packet make_send_packet(uint32_t seq_num, const uint8_t *payload, uint16_t payload_size)
    {
        potr_packet pkt = {};

        pkt.seq_num = seq_num;
        pkt.payload = payload;
        pkt.payload_size = htons(payload_size);
        return pkt;
    }
};

// 初期化と同一サイズ再初期化でバッファーが再確保されず状態がリセットされることの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, initInitializesStateAndReusesBuffersOnSameSize)
{
    // Arrange
    potr_packet *first_packets; // [状態] - 初回確保時のバッファー アドレスを記録する。

    // Pre-Assert

    // Act
    int actual_ret_null = potr_internal_window_init(
        nullptr, 0U, 8U, 128U); // [手順] - win に nullptr を指定して potr_internal_window_init() を呼び出す。
    int actual_ret_first = potr_internal_window_init(
        &win, 100U, 8U, 128U); // [手順] - initial_seq に 100 を指定して potr_internal_window_init() を呼び出す。
    first_packets = win.packets;
    int actual_ret_second = potr_internal_window_init(
        &win, 200U, 8U,
        128U); // [手順] - 同一サイズで initial_seq に 200 を指定して potr_internal_window_init() を呼び出す。

    // Assert
    // [確認_異常系] - win が nullptr の場合に potr_internal_window_init() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, actual_ret_null);
    // [確認_正常系] - initial_seq が 100 の場合に potr_internal_window_init() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret_first);
    // [確認_正常系] - 同一サイズで initial_seq が 200 の場合に potr_internal_window_init() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret_second);
    // [確認_正常系] - win.base_seq が 200U であること。(再初期化時の initial_seq になることの確認)
    EXPECT_EQ(200U, win.base_seq);
    // [確認_正常系] - win.next_seq が 200U であること。(再初期化時の initial_seq になることの確認)
    EXPECT_EQ(200U, win.next_seq);
    // [確認_正常系] - win.packets が first_packets と一致すること。(同一サイズの再初期化でバッファーが再確保されないことの確認)
    EXPECT_EQ(first_packets, win.packets);
    // [確認_正常系] - win.window_size が 8U であること。(再初期化後も window_size が保持されることの確認)
    EXPECT_EQ(8U, win.window_size);
    // [確認_正常系] - win.max_payload が 128U であること。(再初期化後も max_payload が保持されることの確認)
    EXPECT_EQ(128U, win.max_payload);
}
// [サブ手順参照 名前=windowTest.TearDown]

// 送信ウィンドウが満杯のときに push すると最古エントリが evict され、
// evict された通番の send_get が POTR_ERR_NOT_FOUND を返すことの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, sendPushEvictsOldestEntryWhenFull)
{
    // Arrange
    uint8_t payload[4] = {0xAA, 0xBB, 0xCC, 0xDD}; // [状態] - 4 バイトのペイロードを持つパケットを用意する。
    potr_packet out;
    uint32_t seq;

    // [状態] - window_size を 4 とする。
    // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&win, 0U, 4U, 16U));

    // Pre-Assert

    // Act
    for (seq = 0U; seq < 4U; seq++)
    {
        potr_packet pkt = make_send_packet(seq, payload, sizeof(payload));
        int actual_ret_push_fill = potr_internal_window_send_push(
            &win, &pkt); // [手順] - 通番ごとに送信パケットを指定して potr_internal_window_send_push() を呼び出す。
        // [確認_正常系 回数=4] - potr_internal_window_send_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, actual_ret_push_fill);
    }
    int full_after_4 = potr_internal_window_send_full(
        &win); // [手順] - 4 件のパケットを格納した直後の状態で potr_internal_window_send_full() を呼び出す。

    // Assert
    // [確認_正常系] - window_size 件 push した直後に potr_internal_window_send_full() の戻り値が 1 であること。(満杯であることの確認)
    EXPECT_EQ(1, full_after_4);

    // Act_2
    potr_packet pkt = make_send_packet(4U, payload, sizeof(payload));
    int actual_ret_push = potr_internal_window_send_push(
        &win,
        &pkt); // [手順] - 満杯のウィンドウに 5 件目のパケットを指定して potr_internal_window_send_push() を呼び出す。
    int actual_ret_evicted = potr_internal_window_send_get(
        &win, 0U,
        &out); // [手順] - ウィンドウから除外された通番 0 を指定して potr_internal_window_send_get() を呼び出す。
    int actual_ret_latest = potr_internal_window_send_get(
        &win, 4U, &out); // [手順] - 最新の通番 4 を指定して potr_internal_window_send_get() を呼び出す。

    // Assert_2
    // [確認_正常系] - 満杯状態で 5 件目を push した場合に potr_internal_window_send_push() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret_push);
    // [確認_異常系] - evict された通番 0 の potr_internal_window_send_get() の戻り値が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, actual_ret_evicted);
    // [確認_正常系] - 通番 4 の場合に potr_internal_window_send_get() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret_latest);
    // [確認_正常系] - win.base_seq が 1U であること。(evict により base_seq が前進することの確認)
    EXPECT_EQ(1U, win.base_seq);
}
// [サブ手順参照 名前=windowTest.TearDown]

// max_payload が 0 の送信ウィンドウが、バッファーを確保せず、通番だけを進めることの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, sendWindowWithoutHistoryOnlyAdvancesSequence)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    uint8_t payload[4] = {0xAA, 0xBB, 0xCC, 0xDD};
    potr_packet out = {};
    uint32_t seq = UINT32_MAX - 1U; // [状態] - 途中で一巡するよう、初期の通番を UINT32_MAX - 1 とする。
    int push_failures = 0;
    int found = 0;
    int full = 0;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_calloc() が呼び出されないこと。(領域を確保しないことの確認)
    EXPECT_CALL(mock_cplat, cplat_calloc(_, _)).Times(0);

    // Act
    // [手順] - max_payload に 0 を指定して potr_internal_window_init() を呼び出す。
    int init_ret = potr_internal_window_init(&win, seq, 4U, 0U);
    for (uint32_t i = 0U; i < 10U; i++)
    {
        potr_packet pkt = make_send_packet(seq + i, payload, sizeof(payload));
        push_failures += (potr_internal_window_send_push(&win, &pkt) != POTR_OK) ? 1 : 0;
        full += potr_internal_window_send_full(&win);
        found += (potr_internal_window_send_get(&win, seq + i, &out) != POTR_ERR_NOT_FOUND) ? 1 : 0;
    } // [手順] - window_size より多い 10 件を登録し、そのたびに、満杯の判定と、登録した通番の取得を行う。
    uint32_t next_seq = win.next_seq;
    potr_packet received = make_recv_packet(next_seq, payload, sizeof(payload));
    int recv_ret = potr_internal_window_recv_push(&win, &received); // [手順] - 受信ウィンドウとして登録を試みる。
    int reinit_ret = potr_internal_window_init(&win, 5U, 4U, 0U);   // [手順] - 通番 5 で初期化し直す。

    // Assert
    EXPECT_EQ(POTR_OK, init_ret); // [確認_正常系] - potr_internal_window_init() の戻り値が POTR_OK であること。
    EXPECT_EQ(0, push_failures);  // [確認_正常系] - 10 件の登録がすべて成功すること。
    EXPECT_EQ(0, full);           // [確認_正常系] - 満杯と判定しないこと。
    EXPECT_EQ(0, found);          // [確認_異常系] - 登録した通番の取得が、すべて POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(8U, next_seq);      // [確認_正常系] - 次に割り当てる通番が、一巡をまたいで 10 進み、8 であること。
    // [確認_異常系] - 受信ウィンドウとしての登録の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, recv_ret);
    EXPECT_EQ(POTR_OK, reinit_ret);       // [確認_正常系] - 初期化し直しの戻り値が POTR_OK であること。
    EXPECT_EQ(5U, win.next_seq);          // [確認_正常系] - win.next_seq が 5 であること。
    EXPECT_EQ(nullptr, win.packets);      // [確認_正常系] - win.packets が NULL であること。
    EXPECT_EQ(nullptr, win.payload_pool); // [確認_正常系] - win.payload_pool が NULL であること。
}
// [サブ手順参照 名前=windowTest.TearDown]

// send_get がプール スロットへディープ コピーされたペイロードを返し、
// ウィンドウ範囲外の通番に POTR_ERR_NOT_FOUND を返すことの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, sendGetReturnsDeepCopiedPayload)
{
    // Arrange
    uint8_t payload[3] = {0x01, 0x02, 0x03}; // [状態] - ディープ コピー検証用のペイロード 3 バイトを用意する。
    potr_packet out;

    // [状態] - window_size を 4 とする。
    // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&win, 0U, 4U, 16U));

    // Pre-Assert

    // Act
    {
        potr_packet pkt = make_send_packet(0U, payload, sizeof(payload));
        int actual_ret_push = potr_internal_window_send_push(
            &win,
            &pkt); // [手順] - ディープ コピーを確認するパケットを指定して potr_internal_window_send_push() を呼び出す。
        // [状態確認] - potr_internal_window_send_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, actual_ret_push);
    }
    payload[0] =
        0xFF; // [手順] - potr_internal_window_send_push() の呼び出し後に元バッファーを書き換え、ディープ コピーであることを確認する。
    int actual_ret_get = potr_internal_window_send_get(&win, 0U, &out);
    int actual_ret_out_of_range = potr_internal_window_send_get(
        &win, 99U, &out); // [手順] - 範囲外の通番を指定して potr_internal_window_send_get() を呼び出す。

    // Assert
    // [確認_正常系] - 通番 0 の場合に potr_internal_window_send_get() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret_get);
    // [確認_正常系] - out.payload[0] が 0x01 であること。(push 時点のペイロードがディープ コピーで保持されることの確認)
    EXPECT_EQ(0x01, out.payload[0]);
    // [確認_異常系] - 範囲外の通番 99 の potr_internal_window_send_get() の戻り値が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, actual_ret_out_of_range);
}
// [サブ手順参照 名前=windowTest.TearDown]

// 2 の累乗でないウィンドウでも、通番周回前後の送信パケットを別スロットで保持することの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, sendGetKeepsPacketsDistinctAcrossSequenceWrap)
{
    // Arrange
    uint8_t payload[1] = {0x42}; // [状態] - 送信パケットのペイロード 1 バイトを用意する。
    potr_packet out_before_wrap;
    potr_packet out_at_wrap;
    potr_packet out_after_wrap;

    // [状態] - サイズ 3 で通番上限をまたぐ送信ウィンドウを用意する。
    // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&win, UINT32_MAX - 1U, 3U, 16U));

    // Pre-Assert

    // Act
    potr_packet packet_before_wrap = make_send_packet(UINT32_MAX - 1U, payload, sizeof(payload));
    potr_packet packet_at_wrap = make_send_packet(UINT32_MAX, payload, sizeof(payload));
    potr_packet packet_after_wrap = make_send_packet(0U, payload, sizeof(payload));
    int actual_ret_push_before = potr_internal_window_send_push(
        &win,
        &packet_before_wrap); // [手順] - 周回前の 3 通番のパケットを順に指定して potr_internal_window_send_push() を呼び出す。
    // [状態確認] - 周回前の通番の場合に potr_internal_window_send_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, actual_ret_push_before);
    int actual_ret_push_at = potr_internal_window_send_push(
        &win,
        &packet_at_wrap); // [手順] - 通番上限の送信パケットを指定して potr_internal_window_send_push() を呼び出す。
    // [状態確認] - 通番上限の場合に potr_internal_window_send_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, actual_ret_push_at);
    int actual_ret_push_after = potr_internal_window_send_push(
        &win,
        &packet_after_wrap); // [手順] - 周回後の送信パケットを指定して potr_internal_window_send_push() を呼び出す。
    // [状態確認] - 周回後の通番の場合に potr_internal_window_send_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, actual_ret_push_after);
    int actual_before_wrap = potr_internal_window_send_get(&win, UINT32_MAX - 1U, &out_before_wrap);
    int actual_at_wrap = potr_internal_window_send_get(&win, UINT32_MAX, &out_at_wrap);
    int actual_after_wrap = potr_internal_window_send_get(&win, 0U, &out_after_wrap);

    // Assert
    // [確認_正常系] - 通番が UINT32_MAX - 1U の場合に potr_internal_window_send_get() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_before_wrap);
    // [確認_正常系] - 通番が UINT32_MAX の場合に potr_internal_window_send_get() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_at_wrap);
    // [確認_正常系] - 通番が 0U の場合に potr_internal_window_send_get() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_after_wrap);
    // [確認_正常系] - out_before_wrap.seq_num が UINT32_MAX - 1U であること。(周回前の先頭通番が保持されることの確認)
    EXPECT_EQ(UINT32_MAX - 1U, out_before_wrap.seq_num);
    // [確認_正常系] - out_at_wrap.seq_num が UINT32_MAX であること。(通番上限が保持されることの確認)
    EXPECT_EQ(UINT32_MAX, out_at_wrap.seq_num);
    // [確認_正常系] - out_after_wrap.seq_num が 0U であること。(周回後の通番 0 が保持されることの確認)
    EXPECT_EQ(0U, out_after_wrap.seq_num);
}
// [サブ手順参照 名前=windowTest.TearDown]

// 順序どおりに push したパケットが pop で順に取り出せ、空ウィンドウの pop が POTR_ERR_EMPTY を返すことの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, recvPushAndPopDeliversInOrder)
{
    // Arrange
    uint8_t payload[2] = {0x10, 0x20}; // [状態] - 受信パケットのペイロード 2 バイトを用意する。
    potr_packet out;

    // [状態] - base_seq を 0 とする。
    // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&win, 0U, 4U, 16U));

    // Pre-Assert

    // Act
    {
        potr_packet pkt0 = make_recv_packet(0U, payload, sizeof(payload));
        potr_packet pkt1 = make_recv_packet(1U, payload, sizeof(payload));
        int actual_ret_push0 = potr_internal_window_recv_push(
            &win, &pkt0); // [手順] - seq が 0、1 のパケットを順に指定して potr_internal_window_recv_push() を呼び出す。
        // [確認_正常系] - seq が 0 の場合に potr_internal_window_recv_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, actual_ret_push0);
        int actual_ret_push1 = potr_internal_window_recv_push(&win, &pkt1);
        // [確認_正常系] - seq が 1 の場合に potr_internal_window_recv_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, actual_ret_push1);
    }
    int actual_ret_pop0 = potr_internal_window_recv_pop(&win, &out);
    uint32_t seq0 = out.seq_num;
    int actual_ret_pop1 = potr_internal_window_recv_pop(&win, &out);
    uint32_t seq1 = out.seq_num;
    int actual_ret_pop_empty = potr_internal_window_recv_pop(
        &win, &out); // [手順] - ウィンドウが空になった状態で potr_internal_window_recv_pop() を呼び出す。

    // Assert
    // [確認_正常系] - 1 件目の potr_internal_window_recv_pop() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret_pop0);
    EXPECT_EQ(0U, seq0); // [確認_正常系] - seq0 が 0U であること。(1 件目が通番 0 で取り出されることの確認)
    // [確認_正常系] - 2 件目の potr_internal_window_recv_pop() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret_pop1);
    // [確認_正常系] - seq1 が 1U であること。(2 件目が通番 1 で取り出され、通番順が保たれることの確認)
    EXPECT_EQ(1U, seq1);
    // [確認_異常系] - 空ウィンドウの potr_internal_window_recv_pop() の戻り値が POTR_ERR_EMPTY であること。
    EXPECT_EQ(POTR_ERR_EMPTY, actual_ret_pop_empty);
}
// [サブ手順参照 名前=windowTest.TearDown]

// 2 の累乗でないウィンドウでも、通番周回前後の受信パケットを順に取り出せることの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, recvPushAndPopAcrossSequenceWrap)
{
    // Arrange
    uint8_t payload[1] = {0x24}; // [状態] - 受信パケットのペイロード 1 バイトを用意する。
    potr_packet out;
    uint32_t actual_sequences[3] = {};

    // [状態] - サイズ 3 で通番上限をまたぐ受信ウィンドウを用意する。
    // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&win, UINT32_MAX - 1U, 3U, 16U));

    // Pre-Assert

    // Act
    potr_packet packet_before_wrap = make_recv_packet(UINT32_MAX - 1U, payload, sizeof(payload));
    potr_packet packet_at_wrap = make_recv_packet(UINT32_MAX, payload, sizeof(payload));
    potr_packet packet_after_wrap = make_recv_packet(0U, payload, sizeof(payload));
    int actual_ret_push_before = potr_internal_window_recv_push(
        &win,
        &packet_before_wrap); // [手順] - 周回前の 3 通番のパケットを順に指定して potr_internal_window_recv_push() を呼び出す。
    // [確認_正常系] - 周回前の通番の場合に potr_internal_window_recv_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, actual_ret_push_before);
    int actual_ret_push_at = potr_internal_window_recv_push(
        &win,
        &packet_at_wrap); // [手順] - 通番上限の受信パケットを指定して potr_internal_window_recv_push() を呼び出す。
    // [確認_正常系] - 通番上限の場合に potr_internal_window_recv_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, actual_ret_push_at);
    int actual_ret_push_after = potr_internal_window_recv_push(
        &win,
        &packet_after_wrap); // [手順] - 周回後の受信パケットを指定して potr_internal_window_recv_push() を呼び出す。
    // [確認_正常系] - 周回後の通番の場合に potr_internal_window_recv_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, actual_ret_push_after);
    for (size_t i = 0U; i < 3U; i++)
    {
        int actual_ret_pop = potr_internal_window_recv_pop(
            &win,
            &out); // [手順] - 格納した 3 パケットを順に取り出すため、ウィンドウを指定して potr_internal_window_recv_pop() を呼び出す。
        // [確認_正常系 回数=3] - potr_internal_window_recv_pop() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, actual_ret_pop);
        actual_sequences[i] = out.seq_num;
    }

    // Assert
    // [確認_正常系] - actual_sequences[0] が UINT32_MAX - 1U であること。(周回前の先頭通番を最初に取り出すことの確認)
    EXPECT_EQ(UINT32_MAX - 1U, actual_sequences[0]);
    // [確認_正常系] - actual_sequences[1] が UINT32_MAX であること。(通番上限を 2 番目に取り出すことの確認)
    EXPECT_EQ(UINT32_MAX, actual_sequences[1]);
    // [確認_正常系] - actual_sequences[2] が 0U であること。(周回後の通番 0 を最後に取り出すことの確認)
    EXPECT_EQ(0U, actual_sequences[2]);
}
// [サブ手順参照 名前=windowTest.TearDown]

// 先行パケット到着時に欠番が NACK 対象となり pop が保留され、
// 欠番補充後に NACK が解消して全パケットを順に取り出せることの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, recvOutOfOrderDetectsGapAndRecovers)
{
    // Arrange
    uint8_t payload[1] = {0x77}; // [状態] - 受信パケットのペイロード 1 バイトを用意する。
    potr_packet out;
    uint32_t nack_num = 999U;

    // [状態] - base_seq を 0 とする。
    // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&win, 0U, 8U, 16U));

    // Pre-Assert

    // Act
    potr_packet pkt2 = make_recv_packet(2U, payload, sizeof(payload));
    int actual_ret_push2 = potr_internal_window_recv_push(
        &win, &pkt2); // [手順] - 先行する seq が 2 のパケットを指定して potr_internal_window_recv_push() を呼び出す。
    int actual_ret_gap = potr_internal_window_recv_needs_nack(
        &win, &nack_num); // [手順] - 通番に欠番がある状態で potr_internal_window_recv_needs_nack() を呼び出す。
    int actual_ret_pop_blocked = potr_internal_window_recv_pop(
        &win, &out); // [手順] - 欠番が未解消の状態で potr_internal_window_recv_pop() を呼び出す。

    // Assert
    // [確認_正常系] - seq が 2 の場合に potr_internal_window_recv_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, actual_ret_push2);
    // [確認_正常系] - 先行パケット到着時に potr_internal_window_recv_needs_nack() の戻り値が 1 であること。(欠番が検出されることの確認)
    EXPECT_EQ(1, actual_ret_gap);
    EXPECT_EQ(0U, nack_num); // [確認_正常系] - nack_num が 0U であること。(NACK 対象が next_seq であることの確認)
    // [確認_異常系] - 欠番未解消時の potr_internal_window_recv_pop() の戻り値が POTR_ERR_EMPTY であること。
    EXPECT_EQ(POTR_ERR_EMPTY, actual_ret_pop_blocked);

    // Act_2
    potr_packet pkt0 = make_recv_packet(0U, payload, sizeof(payload));
    potr_packet pkt1 = make_recv_packet(1U, payload, sizeof(payload));
    int actual_ret_push0 = potr_internal_window_recv_push(
        &win,
        &pkt0); // [手順] - 欠番を埋める seq が 0、1 のパケットを指定して potr_internal_window_recv_push() を呼び出す。
    int actual_ret_push1 = potr_internal_window_recv_push(&win, &pkt1);
    int actual_ret_no_gap = potr_internal_window_recv_needs_nack(
        &win, &nack_num); // [手順] - 欠番を補充した状態で potr_internal_window_recv_needs_nack() を呼び出す。
    int pop_count = 0;
    while (potr_internal_window_recv_pop(&win, &out) == POTR_OK)
    {
        pop_count++;
    }

    // Assert_2
    // [確認_正常系] - seq が 0 の場合に potr_internal_window_recv_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, actual_ret_push0);
    // [確認_正常系] - seq が 1 の場合に potr_internal_window_recv_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, actual_ret_push1);
    // [確認_正常系] - 欠番解消後に potr_internal_window_recv_needs_nack() の戻り値が 0 であること。(NACK が不要であることの確認)
    EXPECT_EQ(0, actual_ret_no_gap);
    EXPECT_EQ(3, pop_count); // [確認_正常系] - pop_count が 3 であること。(3 件すべて順に取り出せることの確認)
}
// [サブ手順参照 名前=windowTest.TearDown]

// ウィンドウ範囲外の通番の push が拒絶され、同一通番の重複 push が成功扱い (べき等) になることの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, recvPushRejectsOutOfWindowAndAcceptsDuplicate)
{
    // Arrange
    uint8_t payload[1] = {0x55}; // [状態] - 受信パケットのペイロード 1 バイトを用意する。

    // [状態] - window_size を 4 とする。
    // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&win, 0U, 4U, 16U));

    // Pre-Assert

    // Act
    potr_packet pkt_out = make_recv_packet(4U, payload, sizeof(payload));
    int actual_ret_out = potr_internal_window_recv_push(
        &win,
        &pkt_out); // [手順] - base_seq + window_size の通番のパケットを指定して potr_internal_window_recv_push() を呼び出す。
    potr_packet pkt0 = make_recv_packet(0U, payload, sizeof(payload));
    int actual_ret_first = potr_internal_window_recv_push(&win, &pkt0);
    int actual_ret_dup = potr_internal_window_recv_push(
        &win, &pkt0); // [手順] - 同一通番のパケットを重複して指定して potr_internal_window_recv_push() を呼び出す。

    // Assert
    // [確認_異常系] - 範囲外通番の potr_internal_window_recv_push() の戻り値が POTR_ERR_OUT_OF_WINDOW であること。
    EXPECT_EQ(POTR_ERR_OUT_OF_WINDOW, actual_ret_out);
    // [確認_正常系] - 範囲内の通番の場合に potr_internal_window_recv_push() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret_first);
    // [確認_正常系] - 同一通番の重複 push の場合に potr_internal_window_recv_push() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret_dup);
}
// [サブ手順参照 名前=windowTest.TearDown]

// 到着済み問い合わせが非ゼロ基点でも、格納時と同じ循環スロットを参照することの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, recvHasPacketUsesStableIndexWithNonzeroBase)
{
    // Arrange
    uint8_t payload[1] = {0x5a}; // [状態] - 受信パケットのペイロード 1 バイトを用意する。
    potr_packet pkt12 = make_recv_packet(12U, payload, sizeof(payload));
    // [状態] - 非ゼロ基点 10 のウィンドウを用意する。
    // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&win, 10U, 4U, 16U));
    // [状態] - 基点から 2 先の通番 12 を格納する。
    // [状態確認] - potr_internal_window_recv_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_recv_push(&win, &pkt12));

    // Pre-Assert

    // Act
    int actual_has_12 = potr_internal_window_recv_has_packet(
        &win,
        12U); // [手順] - 非ゼロ基点のウィンドウに到着済みの通番を指定して potr_internal_window_recv_has_packet() を呼び出す。
    int actual_has_11 = potr_internal_window_recv_has_packet(
        &win, 11U); // [手順] - 未着の通番を指定して potr_internal_window_recv_has_packet() を呼び出す。
    int actual_has_outside = potr_internal_window_recv_has_packet(
        &win, 14U); // [手順] - ウィンドウ外の通番を指定して potr_internal_window_recv_has_packet() を呼び出す。

    // Assert
    // [確認_正常系] - 通番 12 の場合に potr_internal_window_recv_has_packet() の戻り値が 1 であること。(非ゼロ基点でも到着済みと判定されることの確認)
    EXPECT_EQ(1, actual_has_12);
    // [確認_正常系] - 通番 11 の場合に potr_internal_window_recv_has_packet() の戻り値が 0 であること。(未到着と判定されることの確認)
    EXPECT_EQ(0, actual_has_11);
    // [確認_正常系] - 通番 14 の場合に potr_internal_window_recv_has_packet() の戻り値が 0 であること。(ウィンドウ外の通番が未到着と判定されることの確認)
    EXPECT_EQ(0, actual_has_outside);
}
// [サブ手順参照 名前=windowTest.TearDown]

// 到着済み問い合わせが通番周回後も格納時と同じ循環スロットを参照することの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, recvHasPacketUsesStableIndexAcrossSequenceWrap)
{
    // Arrange
    uint8_t payload[1] = {0x5a}; // [状態] - 受信パケットのペイロード 1 バイトを用意する。
    potr_packet pkt0 = make_recv_packet(0U, payload, sizeof(payload));

    // [状態] - UINT32_MAX をまたぐウィンドウを用意する。
    // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&win, UINT32_MAX - 1U, 3U, 16U));
    // [状態] - 周回後の通番 0 を格納する。
    // [状態確認] - potr_internal_window_recv_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_recv_push(&win, &pkt0));

    // Pre-Assert

    // Act
    int actual_has_wrapped = potr_internal_window_recv_has_packet(
        &win, 0U); // [手順] - 周回後の到着済み通番を指定して potr_internal_window_recv_has_packet() を呼び出す。

    // Assert
    // [確認_正常系] - 通番 0 の場合に potr_internal_window_recv_has_packet() の戻り値が 1 であること。(周回後の通番が到着済みと判定されることの確認)
    EXPECT_EQ(1, actual_has_wrapped);
}
// [サブ手順参照 名前=windowTest.TearDown]

// NULL および解放済みのウィンドウに対して未到着と判定することの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, recvHasPacketReturnsFalseForUnavailableWindow)
{
    // Arrange
    // [状態] - 解放済み状態を作るため初期化する。
    // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&win, 0U, 4U, 16U));
    potr_internal_window_dispose(&win); // [状態] - ウィンドウを解放済みにする。

    // Pre-Assert

    // Act
    int actual_null = potr_internal_window_recv_has_packet(
        nullptr, 0U); // [手順] - win に nullptr を指定して potr_internal_window_recv_has_packet() を呼び出す。
    int actual_disposed = potr_internal_window_recv_has_packet(
        &win, 0U); // [手順] - 解放済みウィンドウを指定して potr_internal_window_recv_has_packet() を呼び出す。

    // Assert
    // [確認_異常系] - win が nullptr の場合に potr_internal_window_recv_has_packet() の戻り値が 0 であること。(未到着と判定されることの確認)
    EXPECT_EQ(0, actual_null);
    // [確認_異常系] - 解放済みウィンドウの場合に potr_internal_window_recv_has_packet() の戻り値が 0 であること。(未到着と判定されることの確認)
    EXPECT_EQ(0, actual_disposed);
}
// [サブ手順参照 名前=windowTest.TearDown]

// reset が全スロットを無効化し base_seq および next_seq を新基点に設定することの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, recvResetClearsSlotsAndSetsNewBase)
{
    // Arrange
    uint8_t payload[1] = {0x99}; // [状態] - 受信パケットのペイロード 1 バイトを用意する。
    potr_packet out;

    // [状態] - base_seq を 0 とする。
    // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&win, 0U, 4U, 16U));
    {
        potr_packet pkt = make_recv_packet(0U, payload, sizeof(payload));
        // [状態] - スロットにパケットを格納しておく。
        // [状態確認] - potr_internal_window_recv_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_window_recv_push(&win, &pkt));
    }

    // Pre-Assert

    // Act
    potr_internal_window_recv_reset(
        &win, 500U); // [手順] - 新基点 500 を指定して potr_internal_window_recv_reset() を呼び出す。
    int actual_ret_pop = potr_internal_window_recv_pop(&win, &out);

    // Assert
    EXPECT_EQ(500U, win.base_seq); // [確認_正常系] - win.base_seq が 500U であること。(新基点になることの確認)
    EXPECT_EQ(500U, win.next_seq); // [確認_正常系] - win.next_seq が 500U であること。(新基点になることの確認)
    // [確認_正常系] - リセット後の potr_internal_window_recv_pop() の戻り値が POTR_ERR_EMPTY であること。(格納済みスロットが無効化されることの確認)
    EXPECT_EQ(POTR_ERR_EMPTY, actual_ret_pop);
}
// [サブ手順参照 名前=windowTest.TearDown]

// 最も古い保持中の通番と、続けて取り出せるパケットの到着経路の印の和を返すことの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, recvReportsFirstHeldAndRunPathsAcrossSequenceWrap)
{
    // Arrange
    uint8_t payload[1] = {0x99};
    const uint32_t base = UINT32_MAX - 1U;
    uint32_t held_seq = 0U;
    // [状態] - 途中で一巡するよう、基点を UINT32_MAX - 1 とする。
    // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&win, base, 8U, 16U));

    // Pre-Assert

    // Act
    int empty_ret = potr_internal_window_recv_first_held(&win, &held_seq); // [手順] - 何も持たない状態で調べる。
    uint8_t empty_paths = potr_internal_window_recv_run_paths(&win);
    for (uint32_t offset : {2U, 3U, 5U})
    {
        potr_packet pkt = make_recv_packet(base + offset, payload, sizeof(payload));
        // [状態確認] - potr_internal_window_recv_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_window_recv_push(&win, &pkt));
        potr_internal_window_recv_mark_path(&win, base + offset, static_cast<int>(offset));
    } // [手順] - 基点から 2、3、5 番目の通番を格納し、経路 2、3、5 の印を付ける。
    potr_internal_window_recv_mark_path(&win, base + 2U,
                                        0); // [手順] - 2 番目の通番の複製が、経路 0 から届いたものとする。
    potr_internal_window_recv_mark_path(&win, base + 4U, 1); // [手順] - 保持していない通番に、印を付けようとする。
    potr_internal_window_recv_mark_path(&win, base + 2U, (int)POTR_MAX_PATH); // [手順] - 範囲外の経路番号を指定する。
    int held_ret = potr_internal_window_recv_first_held(&win, &held_seq);
    uint8_t gap_paths = potr_internal_window_recv_run_paths(&win);
    potr_internal_window_recv_skip(&win, base + 2U); // [手順] - 欠番を飛ばし、基点を 2 番目の通番へ進める。
    uint8_t run_paths = potr_internal_window_recv_run_paths(&win);

    // Assert
    EXPECT_EQ(0,
              empty_ret); // [確認_正常系] - 何も持たない場合の potr_internal_window_recv_first_held() が 0 であること。
    EXPECT_EQ(0U, empty_paths); // [確認_正常系] - 何も持たない場合の印の和が 0 であること。
    EXPECT_EQ(1,
              held_ret); // [確認_正常系] - 保持している場合の potr_internal_window_recv_first_held() が 1 であること。
    EXPECT_EQ(base + 2U, held_seq); // [確認_正常系] - 最も古い通番が、基点から 2 番目であること。
    EXPECT_EQ(0U, gap_paths);       // [確認_正常系] - 次に期待する通番が欠けている間は、印の和が 0 であること。
    // [確認_正常系] - 飛ばした後の印の和が、続けて取り出せる 2 番目と 3 番目の経路 0、2、3 だけであること。
    EXPECT_EQ((1U << 0) | (1U << 2) | (1U << 3), run_paths);
}
// [サブ手順参照 名前=windowTest.TearDown]

// 同じ格納場所を使う 1 周前のパケットの到着経路の印が、新しいパケットに残らないことの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, recvForgetsPathsOfPreviousPacketInSameSlot)
{
    // Arrange
    uint8_t payload[1] = {0x99};
    potr_packet out;
    // [状態] - 通番 2 が通番 0 と同じ格納場所を使うよう、受信ウィンドウの大きさを 2 とする。
    // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&win, 0U, 2U, 16U));

    // Pre-Assert

    // Act
    for (uint32_t seq = 0U; seq < 2U; seq++)
    {
        potr_packet pkt = make_recv_packet(seq, payload, sizeof(payload));
        // [状態確認] - potr_internal_window_recv_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_window_recv_push(&win, &pkt));
        potr_internal_window_recv_mark_path(&win, seq, 1);
        // [状態確認] - potr_internal_window_recv_pop() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_window_recv_pop(&win, &out));
    } // [手順] - 通番 0 と 1 を経路 1 から受け取り、取り出す。
    potr_packet next = make_recv_packet(2U, payload, sizeof(payload));
    int actual_ret_push = potr_internal_window_recv_push(&win, &next);
    potr_internal_window_recv_mark_path(&win, 2U, 0); // [手順] - 通番 2 を経路 0 から受け取る。
    uint8_t actual_paths = potr_internal_window_recv_run_paths(&win);

    // Assert
    EXPECT_EQ(POTR_OK,
              actual_ret_push); // [確認_正常系] - potr_internal_window_recv_push() の戻り値が POTR_OK であること。
    EXPECT_EQ(1U << 0, actual_paths); // [確認_正常系] - 印の和が、通番 2 を受け取った経路 0 だけであること。
}
// [サブ手順参照 名前=windowTest.TearDown]

// 基点を進める処理が、先に保持しているパケットを残し、手前のパケットと印を捨てることの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, recvSkipKeepsLaterPackets)
{
    // Arrange
    uint8_t payload[1] = {0x99};
    potr_packet out = {};
    // [状態] - 基点を 100、大きさを 4 とする。
    // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&win, 100U, 4U, 16U));
    for (uint32_t seq : {101U, 103U})
    {
        potr_packet pkt = make_recv_packet(seq, payload, sizeof(payload));
        // [状態] - 通番 101 と 103 を、経路 1 の印を付けて格納しておく。
        // [状態確認] - potr_internal_window_recv_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_window_recv_push(&win, &pkt));
        potr_internal_window_recv_mark_path(&win, seq, 1);
    }

    // Pre-Assert

    // Act
    potr_internal_window_recv_skip(&win, 99U); // [手順] - 基点より前の 99 を指定する。
    uint32_t next_after_back = win.next_seq;
    potr_internal_window_recv_skip(&win, 103U);              // [手順] - 保持している 103 まで進める。
    int pop_ret = potr_internal_window_recv_pop(&win, &out); // [手順] - 103 を取り出す。
    // [手順] - 飛ばした 101 と同じ位置になる通番 105 を格納する。
    potr_packet reused = make_recv_packet(105U, payload, sizeof(payload));
    int push_ret = potr_internal_window_recv_push(&win, &reused);
    int skipped_has = potr_internal_window_recv_has_packet(&win, 104U);
    potr_internal_window_recv_skip(&win, 1000U); // [手順] - 大きさより先の 1000 まで進める。

    // Assert
    EXPECT_EQ(100U, next_after_back); // [確認_正常系] - 基点より前の指定では、next_seq が 100 のままであること。
    EXPECT_EQ(POTR_OK, pop_ret);      // [確認_正常系] - 103 を取り出せること。
    EXPECT_EQ(103U, out.seq_num);     // [確認_正常系] - 取り出した通番が 103 であること。
    EXPECT_EQ(POTR_OK, push_ret);     // [確認_正常系] - 進めた後の範囲の通番を格納できること。
    EXPECT_EQ(0, skipped_has);        // [確認_正常系] - 届いていない 104 を、届いたと判定しないこと。
    EXPECT_EQ(1000U, win.next_seq);   // [確認_正常系] - 大きさより先へ進めた後の next_seq が 1000 であること。
    EXPECT_EQ(1000U, win.base_seq);   // [確認_正常系] - 大きさより先へ進めた後の base_seq が 1000 であること。
    // [確認_正常系] - 大きさより先へ進めた後は、保持しているパケットがないこと。
    EXPECT_EQ(POTR_ERR_EMPTY, potr_internal_window_recv_pop(&win, &out));
}
// [サブ手順参照 名前=windowTest.TearDown]

// 再送を待つ印を、付けた順によらず古い通番から取り出し、重ねて付けても 1 つであることの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, resendMarksAreTakenFromOldest)
{
    // Arrange
    uint8_t payload[1] = {0x11};
    const uint32_t base = UINT32_MAX - 1U; // [状態] - 途中で一巡するよう、初期の通番を UINT32_MAX - 1 とする。
    std::vector<int> mark_rets;
    std::vector<int> marked;
    std::vector<uint32_t> taken;
    uint32_t seq = 77U;
    uint32_t untouched = 77U;
    // [状態] - window_size を 4 とする。
    // [状態確認] - potr_internal_window_send_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_init(&win, base, 4U, 16U, 1));
    for (uint32_t i = 0U; i < 6U; i++)
    {
        potr_packet pkt = make_send_packet(base + i, payload, sizeof(payload));
        // [状態] - 6 個のパケットを登録し、base + 2 から base + 5 までを保持した状態にする。
        // [状態確認] - potr_internal_window_send_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_window_send_push(&win, &pkt));
    }

    // Pre-Assert

    // Act
    // [手順] - 印がない状態で potr_internal_window_send_first_resend() を呼び出す。
    const int none_ret = potr_internal_window_send_first_resend(&win, &untouched, &requester);
    for (const uint32_t offset : {5U, 2U, 4U, 5U})
    {
        // [手順] - base + 5、base + 2、base + 4、base + 5 の順に potr_internal_window_send_mark_resend() を呼び出す。
        mark_rets.push_back(potr_internal_window_send_mark_resend(&win, base + offset, &requester));
    }
    for (uint32_t offset = 2U; offset < 6U; offset++)
    {
        // [手順] - base + 2 から base + 5 までを指定して potr_internal_window_send_is_resend_marked() を呼び出す。
        marked.push_back(potr_internal_window_send_is_resend_marked(&win, base + offset));
    }
    while (taken.size() < 10U && potr_internal_window_send_first_resend(&win, &seq, &requester) != 0)
    {
        taken.push_back(seq - base);
        potr_internal_window_send_clear_resend(&win, seq); // [手順] - 印がなくなるまで、最も古い通番を調べて印を消す。
    }

    // Assert
    EXPECT_EQ(0, none_ret);    // [確認_正常系] - 印がない場合の戻り値が 0 であること。
    EXPECT_EQ(77U, untouched); // [確認_正常系] - untouched が 77 であること。(印がない場合に出力先を変えないことの確認)
    EXPECT_THAT(mark_rets, Each(POTR_OK)); // [確認_正常系] - mark_rets の 4 件が、すべて POTR_OK であること。
    // [確認_正常系] - marked が 1、0、1、1 であること。(印を付けた通番だけが 1 であることの確認)
    EXPECT_THAT(marked, ElementsAre(1, 0, 1, 1));
    // [確認_正常系] - taken が 2、4、5 であること。(古い順で、重ねて付けた 5 が 1 回だけであることの確認)
    EXPECT_THAT(taken, ElementsAre(2U, 4U, 5U));
}
// [サブ手順参照 名前=windowTest.TearDown]

// 保持していない通番と不正な引数では、再送を待つ印を付けないことの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, resendMarkRejectsMissingPacket)
{
    // Arrange
    uint8_t payload[1] = {0x22};
    potr_internal_window no_history;
    uint32_t seq = 77U;
    memset(&no_history, 0, sizeof(no_history));
    // [状態] - window_size を 4 とする。
    // [状態確認] - potr_internal_window_send_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_init(&win, 0U, 4U, 16U, 1));
    // [状態] - 控えを持たない送信ウィンドウを用意する。
    // [状態確認] - potr_internal_window_send_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_init(&no_history, 0U, 4U, 0U, 1));
    for (uint32_t i = 0U; i < 6U; i++)
    {
        potr_packet pkt = make_send_packet(i, payload, sizeof(payload));
        // [状態] - 6 個のパケットを両方に登録し、通番 0 と 1 が外れた状態にする。
        // [状態確認] - potr_internal_window_send_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_window_send_push(&win, &pkt));
        // [状態確認] - 控えを持たないウィンドウへの登録の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_window_send_push(&no_history, &pkt));
    }

    // Pre-Assert

    // Act
    // [手順] - 外れた通番 1 と、まだ送っていない通番 6 を指定して potr_internal_window_send_mark_resend() を呼び出す。
    const int evicted_ret = potr_internal_window_send_mark_resend(&win, 1U, &requester);
    const int future_ret = potr_internal_window_send_mark_resend(&win, 6U, &requester);
    // [手順] - 控えを持たないウィンドウと、nullptr を指定して potr_internal_window_send_mark_resend() を呼び出す。
    const int no_history_ret = potr_internal_window_send_mark_resend(&no_history, 5U, &requester);
    const int null_ret = potr_internal_window_send_mark_resend(nullptr, 5U, &requester);
    const int kept_ret = potr_internal_window_send_mark_resend(&win, 5U, &requester); // [手順] - 通番 5 に印を付ける。
    potr_internal_window_send_clear_resend(&win,
                                           1U); // [手順] - 通番 5 と同じ要素を使っていた、外れた通番 1 の印を消す。
    const int kept_marked = potr_internal_window_send_is_resend_marked(&win, 5U); // [手順] - 通番 5 の印を調べる。
    potr_internal_window_send_clear_resend(&win, 5U);                             // [手順] - 通番 5 の印を消す。
    potr_internal_window_send_clear_resend(nullptr, 1U); // [手順] - nullptr を指定して印を消す。
    // [手順] - それぞれの引数に nullptr を指定して potr_internal_window_send_first_resend() を呼び出す。
    const int first_null_win_ret = potr_internal_window_send_first_resend(nullptr, &seq, &requester);
    const int first_null_out_ret = potr_internal_window_send_first_resend(&win, nullptr, &requester);
    const int first_ret = potr_internal_window_send_first_resend(&win, &seq, &requester);
    // [手順] - 外れた通番 1 と、nullptr を指定して potr_internal_window_send_is_resend_marked() を呼び出す。
    const int marked_evicted_ret = potr_internal_window_send_is_resend_marked(&win, 1U);
    const int marked_null_ret = potr_internal_window_send_is_resend_marked(nullptr, 5U);

    // Assert
    EXPECT_EQ(POTR_ERR_NOT_FOUND, evicted_ret); // [確認_異常系] - 外れた通番の戻り値が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, future_ret); // [確認_異常系] - 送る前の通番の戻り値が POTR_ERR_NOT_FOUND であること。
    // [確認_異常系] - 控えを持たないウィンドウの戻り値が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, no_history_ret);
    // [確認_異常系] - win が nullptr の場合の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_ret);
    EXPECT_EQ(POTR_OK, kept_ret);     // [確認_正常系] - kept_ret が POTR_OK であること。
    EXPECT_EQ(1, kept_marked);        // [確認_正常系] - 外れた通番の印を消しても、通番 5 の印が残ること。
    EXPECT_EQ(0, first_null_win_ret); // [確認_異常系] - win が nullptr の場合の戻り値が 0 であること。
    EXPECT_EQ(0, first_null_out_ret); // [確認_異常系] - seq_num_out が nullptr の場合の戻り値が 0 であること。
    EXPECT_EQ(0, first_ret);          // [確認_異常系] - first_ret が 0 であること。(印が 1 つもないことの確認)
    EXPECT_EQ(0, marked_evicted_ret); // [確認_異常系] - 外れた通番の印の有無が 0 であること。
    EXPECT_EQ(0, marked_null_ret);    // [確認_異常系] - win が nullptr の場合の印の有無が 0 であること。

    // Cleanup
    potr_internal_window_dispose(&no_history);
}
// [サブ手順参照 名前=windowTest.TearDown]

// ウィンドウから外れたパケットの印が消え、同じ位置を使う新しいパケットに引き継がれないことの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, resendMarkIsRemovedOnEviction)
{
    // Arrange
    uint8_t payload[1] = {0x33};
    uint32_t seq = 77U;
    // [状態] - window_size を 4 とする。
    // [状態確認] - potr_internal_window_send_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_init(&win, 0U, 4U, 16U, 1));
    for (uint32_t i = 0U; i < 4U; i++)
    {
        potr_packet pkt = make_send_packet(i, payload, sizeof(payload));
        // [状態] - 4 個のパケットを登録する。
        // [状態確認] - potr_internal_window_send_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_window_send_push(&win, &pkt));
    }
    // [状態] - 最も古い通番 0 と、通番 1 に印を付ける。
    // [状態確認] - 通番 0 の potr_internal_window_send_mark_resend() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_mark_resend(&win, 0U, &requester));
    // [状態確認] - 通番 1 の potr_internal_window_send_mark_resend() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_mark_resend(&win, 1U, &requester));

    // Pre-Assert

    // Act
    potr_packet pkt = make_send_packet(4U, payload, sizeof(payload));
    const int push_ret = potr_internal_window_send_push(&win, &pkt); // [手順] - 5 個目を登録し、通番 0 を外す。
    const int first_ret = potr_internal_window_send_first_resend(&win, &seq, &requester);
    const uint32_t first_seq = seq;
    potr_internal_window_send_clear_resend(&win, 1U); // [手順] - 通番 1 の印を消す。
    // [手順] - 通番 0 と同じ位置を使う通番 4 だけが残りうる状態で potr_internal_window_send_first_resend() を呼び出す。
    const int second_ret = potr_internal_window_send_first_resend(&win, &seq, &requester);

    // Assert
    EXPECT_EQ(POTR_OK, push_ret); // [確認_正常系] - potr_internal_window_send_push() の戻り値が POTR_OK であること。
    EXPECT_EQ(1, first_ret);      // [確認_正常系] - 1 回目の戻り値が 1 であること。
    EXPECT_EQ(1U, first_seq);     // [確認_正常系] - first_seq が 1 であること。(通番 0 の印が消えたことの確認)
    EXPECT_EQ(0, second_ret);     // [確認_正常系] - second_ret が 0 であること。(通番 4 に印が移っていないことの確認)
}
// [サブ手順参照 名前=windowTest.TearDown]

// パケットを取り出せない状態になった通番の印も消せることの確認 (呼び出し元が、同じ通番を繰り返し扱わないため)
TEST_F(windowTest, resendMarkOfUnavailablePacketIsCleared)
{
    // Arrange
    // [サブ手順参照 名前=windowTest.SetUp]
    uint8_t payload[1] = {0x44};
    uint32_t seq = 77U;
    potr_packet pkt = make_send_packet(0U, payload, sizeof(payload));
    // [状態確認] - potr_internal_window_send_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_init(&win, 0U, 4U, 16U, 1));
    // [状態確認] - potr_internal_window_send_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_push(&win, &pkt));
    // [状態確認] - potr_internal_window_send_mark_resend() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_mark_resend(&win, 0U, &requester));
    win.valid[0] = 0U; // [状態] - 通番 0 に印を付けた後に、そのパケットを取り出せない状態にする。

    // Pre-Assert

    // Act
    potr_internal_window_send_clear_resend(&win, 0U); // [手順] - 通番 0 の印を消す。
    const int actual_ret = potr_internal_window_send_first_resend(&win, &seq, &requester);

    // Assert
    EXPECT_EQ(0, actual_ret); // [確認_正常系] - actual_ret が 0 であること。
}
// [サブ手順参照 名前=windowTest.TearDown]

// 初期化のやり直しと解放で、再送を待つ印が消えることの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, resendMarksAreClearedByInitAndDispose)
{
    // Arrange
    uint8_t payload[1] = {0x44};
    std::vector<int> found;
    uint32_t seq = 77U;
    int failures = 0;

    // Pre-Assert

    // Act
    for (int round = 0; round < 3; round++)
    {
        // [手順] - 1 回目は確保、2 回目は同じ大きさでのやり直し、3 回目は解放の後の確保として初期化する。
        failures += (potr_internal_window_send_init(&win, 0U, 4U, 16U, 1) != POTR_OK) ? 1 : 0;
        for (uint32_t i = 0U; i < 4U; i++)
        {
            potr_packet pkt = make_send_packet(i, payload, sizeof(payload));
            failures += (potr_internal_window_send_push(&win, &pkt) != POTR_OK) ? 1 : 0;
        }
        // [手順] - 登録し直した後の印を調べる。
        found.push_back(potr_internal_window_send_first_resend(&win, &seq, &requester));
        // [手順] - 通番 2 に印を付ける。
        failures += (potr_internal_window_send_mark_resend(&win, 2U, &requester) != POTR_OK) ? 1 : 0;
        if (round == 1)
        {
            potr_internal_window_dispose(&win); // [手順] - 2 回目の後だけ解放する。
        }
    }

    // Assert
    EXPECT_EQ(0, failures);      // [確認_正常系] - 初期化、登録、印を付ける操作がすべて成功すること。
    EXPECT_THAT(found, Each(0)); // [確認_正常系] - found の 3 件が、すべて 0 であること。(前の印が残らないことの確認)
}
// [サブ手順参照 名前=windowTest.TearDown]

// 再送を待つ印をまとめて消し、保持しているパケットは変えないことの確認
TEST_F(windowTest, allResendMarksAreCleared)
{
    // Arrange
    // [サブ手順参照 名前=windowTest.SetUp]
    uint8_t payload[1] = {0x66};
    uint32_t seq = 77U;
    int failures = 0;
    potr_packet held = {};
    // [状態] - window_size を POTR_MAX_WINDOW_SIZE とし、最初と最後の通番に印を付ける。
    // [状態確認] - potr_internal_window_send_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_init(&win, 0U, POTR_MAX_WINDOW_SIZE, 16U, 1));
    for (uint32_t i = 0U; i < POTR_MAX_WINDOW_SIZE; i++)
    {
        potr_packet pkt = make_send_packet(i, payload, sizeof(payload));
        failures += (potr_internal_window_send_push(&win, &pkt) != POTR_OK) ? 1 : 0;
    }
    failures += (potr_internal_window_send_mark_resend(&win, 0U, &requester) != POTR_OK) ? 1 : 0;
    failures += (potr_internal_window_send_mark_resend(&win, POTR_MAX_WINDOW_SIZE - 1U, &requester) != POTR_OK) ? 1 : 0;
    // [状態確認] - 登録と印を付ける操作が、すべて成功すること。
    ASSERT_EQ(0, failures);

    // Pre-Assert

    // Act
    // [手順] - win と nullptr を指定して potr_internal_window_send_clear_all_resends() を呼び出す。
    potr_internal_window_send_clear_all_resends(&win);
    potr_internal_window_send_clear_all_resends(nullptr);
    const int first_ret = potr_internal_window_send_first_resend(&win, &seq, &requester);
    const int get_ret = potr_internal_window_send_get(&win, 0U, &held);

    // Assert
    EXPECT_EQ(0, first_ret);     // [確認_正常系] - first_ret が 0 であること。
    EXPECT_EQ(POTR_OK, get_ret); // [確認_正常系] - get_ret が POTR_OK であること。
}
// [サブ手順参照 名前=windowTest.TearDown]

// 最大の大きさのウィンドウで、すべてのパケットに印を付けられ、最大を超える大きさは受け付けないことの確認
// [サブ手順参照 名前=windowTest.SetUp]
TEST_F(windowTest, resendMarksCoverMaximumWindow)
{
    // Arrange
    uint8_t payload[1] = {0x55};
    std::vector<uint32_t> taken;
    std::vector<uint32_t> expected;
    uint32_t seq = 0U;
    int failures = 0;

    // Pre-Assert

    // Act
    // [手順] - window_size に POTR_MAX_WINDOW_SIZE + 1 を指定して potr_internal_window_send_init() を呼び出す。
    const int over_ret = potr_internal_window_send_init(&win, 0U, POTR_MAX_WINDOW_SIZE + 1U, 16U, 1);
    // [手順] - window_size に POTR_MAX_WINDOW_SIZE を指定して potr_internal_window_send_init() を呼び出す。
    const int init_ret = potr_internal_window_send_init(&win, 0U, POTR_MAX_WINDOW_SIZE, 16U, 1);
    for (uint32_t i = 0U; i < POTR_MAX_WINDOW_SIZE + 100U; i++)
    {
        potr_packet pkt = make_send_packet(i, payload, sizeof(payload));
        // [手順] - 位置が途中から始まるよう、window_size より 100 個多く登録する。
        failures += (potr_internal_window_send_push(&win, &pkt) != POTR_OK) ? 1 : 0;
    }
    for (uint32_t i = 100U; i < POTR_MAX_WINDOW_SIZE + 100U; i++)
    {
        expected.push_back(i);
        // [手順] - 保持しているすべての通番に印を付ける。
        failures += (potr_internal_window_send_mark_resend(&win, i, &requester) != POTR_OK) ? 1 : 0;
    }
    while (taken.size() <= POTR_MAX_WINDOW_SIZE && potr_internal_window_send_first_resend(&win, &seq, &requester) != 0)
    {
        taken.push_back(seq);
        potr_internal_window_send_clear_resend(&win, seq); // [手順] - 印がなくなるまで、最も古い通番を調べて印を消す。
    }

    // Assert
    // [確認_異常系] - 最大を超える大きさの戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, over_ret);
    EXPECT_EQ(POTR_OK, init_ret); // [確認_正常系] - 最大の大きさの戻り値が POTR_OK であること。
    EXPECT_EQ(0, failures);       // [確認_正常系] - 登録と印を付ける操作がすべて成功すること。
    EXPECT_EQ(expected, taken);   // [確認_正常系] - taken が expected と一致すること。
}
// [サブ手順参照 名前=windowTest.TearDown]

// 印を最後に付けた相手の識別子を返し、相手の指定がない呼び出しを受け付けないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_F(windowTest, resendMarkKeepsLastRequester)
{
    // Arrange
    // [サブ手順参照 名前=windowTest.SetUp]
    uint8_t payload[1] = {0x11};
    potr_packet pkt = make_send_packet(0U, payload, sizeof(payload));
    uint32_t seq = 77U;
    // [状態確認] - potr_internal_window_send_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_init(&win, 0U, 4U, 16U, 1));
    // [状態確認] - potr_internal_window_send_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_push(&win, &pkt));

    // Pre-Assert

    // Act
    std::vector<int> mark_rets;

    for (uint32_t session_id : {11U, 12U})
    {
        requester.session_id = session_id;
        // [手順] - 相手 11、12 の順に、通番 0 に印を付ける。
        mark_rets.push_back(potr_internal_window_send_mark_resend(&win, 0U, &requester));
    }

    const int null_mark_ret = potr_internal_window_send_mark_resend(&win, 0U, nullptr);
    // [手順] - 相手の識別子に nullptr を指定して、印を付ける処理と、最も古い通番を調べる処理を呼び出す。
    const int null_first_ret = potr_internal_window_send_first_resend(&win, &seq, nullptr);
    requester.session_id = 0U;
    // [手順] - 最も古い通番を調べる。
    const int first_ret = potr_internal_window_send_first_resend(&win, &seq, &requester);

    // Assert
    EXPECT_THAT(mark_rets, Each(POTR_OK)); // [確認_正常系] - 2 回とも POTR_OK であること。
    EXPECT_EQ(1, first_ret);               // [確認_正常系] - 印が付いていること。
    EXPECT_EQ(0U, seq);                    // [確認_正常系] - 通番が 0 であること。
    EXPECT_EQ(12U, requester.session_id);  // [確認_正常系] - 相手の識別子が、最後に印を付けた 12 であること。
    // [確認_異常系] - 印を付ける処理の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_mark_ret);
    EXPECT_EQ(0, null_first_ret); // [確認_異常系] - 調べる処理の戻り値が 0 であること。
}
// [サブ手順参照 名前=windowTest.TearDown]

// 再送の記録を、位置ごとに 1 件持ち、その位置を新しい通番に使うとき、控えを捨てたとき、初期化したときに消すことの確認
// potr-req: id=POTR-DELIVERY-QUAL-003; uuid=d061a42f-9ba1-4c5a-95eb-476f5117f0a6
TEST_F(windowTest, resendRecordIsKeptForEachPosition)
{
    // Arrange
    // [サブ手順参照 名前=windowTest.SetUp]
    uint8_t payload[1] = {0x11};
    const uint32_t base = UINT32_MAX - 1U; // [状態] - 途中で一巡するよう、初期の通番を UINT32_MAX - 1 とする。
    int failures = 0;
    // [状態確認] - potr_internal_window_send_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_init(&win, base, 4U, 16U, 1));

    for (uint32_t i = 0U; i < 4U; i++)
    {
        potr_packet pkt = make_send_packet(base + i, payload, sizeof(payload));
        failures += (potr_internal_window_send_push(&win, &pkt) != POTR_OK) ? 1 : 0;
    }

    ASSERT_EQ(0, failures); // [状態確認] - 4 個のパケットを登録できること。

    // Pre-Assert

    // Act
    // [手順] - 記録がない状態で調べた後に、base と base + 3 の再送を記録し、base + 3 は上書きする。
    const potr_internal_response_record *before = potr_internal_window_send_resend_record(&win, base);
    potr_internal_window_send_record_resend(&win, base, {{0U, 5U}, 1U, 0U}, cplat_monotonic_time{1, 0});
    potr_internal_window_send_record_resend(&win, base + 3U, {{0U, 6U}, 1U, 0U}, cplat_monotonic_time{2, 0});
    potr_internal_window_send_record_resend(&win, base + 3U, {{1U, 7U}, 2U, 0U}, cplat_monotonic_time{3, 4});
    // [手順] - 保持していない通番 base + 4 の再送を記録する。
    potr_internal_window_send_record_resend(&win, base + 4U, {{0U, 8U}, 1U, 0U}, cplat_monotonic_time{5, 0});
    const potr_internal_response_record *recorded = potr_internal_window_send_resend_record(&win, base + 3U);
    // [状態確認] - 記録があること。
    ASSERT_NE(nullptr, recorded);
    const potr_internal_response_record copied = *recorded;
    const int first_is_recorded = potr_internal_window_send_resend_record(&win, base) != nullptr;
    potr_packet next = make_send_packet(base + 4U, payload, sizeof(payload));
    // [手順] - base と同じ位置に、次の通番を登録する。
    failures += (potr_internal_window_send_push(&win, &next) != POTR_OK) ? 1 : 0;
    const potr_internal_response_record *evicted = potr_internal_window_send_resend_record(&win, base);
    const potr_internal_response_record *reused = potr_internal_window_send_resend_record(&win, base + 4U);
    potr_internal_window_send_discard(&win); // [手順] - 控えをすべて捨てる。
    const potr_internal_response_record *discarded = potr_internal_window_send_resend_record(&win, base + 3U);
    const potr_internal_response_record *null_window = potr_internal_window_send_resend_record(nullptr, base);

    // Assert
    EXPECT_EQ(0, failures);               // [確認_正常系] - 次の通番を登録できること。
    EXPECT_EQ(nullptr, before);           // [確認_正常系] - 再送する前は記録がないこと。
    EXPECT_EQ(1, first_is_recorded);      // [確認_正常系] - 別の通番を記録しても、base の記録が残ること。
    EXPECT_EQ(1U, copied.counter.hi);     // [確認_正常系] - 送出番号の上位が、後から記録した 1 であること。
    EXPECT_EQ(7U, copied.counter.lo);     // [確認_正常系] - 送出番号の下位が、後から記録した 7 であること。
    EXPECT_EQ(2U, copied.path_count);     // [確認_正常系] - 経路の数が 2 であること。
    EXPECT_EQ(3, copied.sent_at.tv_sec);  // [確認_正常系] - 時刻の秒が 3 であること。
    EXPECT_EQ(4, copied.sent_at.tv_nsec); // [確認_正常系] - 時刻のナノ秒が 4 であること。
    EXPECT_EQ(nullptr, evicted);          // [確認_正常系] - 控えから外れた通番の記録がないこと。
    EXPECT_EQ(nullptr, reused);           // [確認_正常系] - 同じ位置を使う新しい通番に、前の記録が残らないこと。
    EXPECT_EQ(nullptr, discarded);        // [確認_正常系] - 控えを捨てた後は記録がないこと。
    EXPECT_EQ(nullptr, null_window);      // [確認_異常系] - ウィンドウがない場合は記録がないこと。
}
// [サブ手順参照 名前=windowTest.TearDown]

// 再送の記録の領域を、再送の要求に応える送信ウィンドウだけが持ち、同じ大きさで初期化し直しても確保し直さないことの確認
// potr-req: id=POTR-DELIVERY-QUAL-003; uuid=d061a42f-9ba1-4c5a-95eb-476f5117f0a6
TEST_F(windowTest, onlyResendableSendWindowHasResendRecords)
{
    // Arrange
    // [サブ手順参照 名前=windowTest.SetUp]
    uint8_t payload[1] = {0x11};
    potr_packet pkt = make_send_packet(0U, payload, sizeof(payload));
    potr_packet out = {};

    // Pre-Assert

    // Act
    const int plain_ret = potr_internal_window_init(&win, 0U, 4U, 16U); // [手順] - 受信ウィンドウとして初期化する。
    const potr_internal_response_record *plain_records = win.resend_records;
    const potr_internal_packet_session_hdr *plain_requesters = win.resend_requesters;

    // [手順] - can_resend に 0 を指定して送信ウィンドウを初期化し、1 個を登録して、印を付ける処理と記録する処理を呼び出す。
    const int send_ret = potr_internal_window_send_init(&win, 0U, 4U, 16U, 0);
    const potr_internal_response_record *send_records = win.resend_records;
    const int push_ret = potr_internal_window_send_push(&win, &pkt);
    const int get_ret = potr_internal_window_send_get(&win, 0U, &out);
    const int mark_ret = potr_internal_window_send_mark_resend(&win, 0U, &requester);
    potr_internal_window_send_record_resend(&win, 0U, {{0U, 5U}, 1U, 0U}, cplat_monotonic_time{1, 0});
    const potr_internal_response_record *send_record = potr_internal_window_send_resend_record(&win, 0U);
    potr_internal_window_send_discard(&win);

    // [手順] - can_resend に 1 を指定して初期化し、同じ大きさでもう一度初期化する。
    const int resendable_ret = potr_internal_window_send_init(&win, 0U, 4U, 16U, 1);
    const potr_internal_response_record *first_records = win.resend_records;
    const potr_internal_packet_session_hdr *first_requesters = win.resend_requesters;
    const int again_ret = potr_internal_window_send_init(&win, 0U, 4U, 16U, 1);

    // Assert
    EXPECT_EQ(POTR_OK, plain_ret);           // [確認_正常系] - 受信ウィンドウの初期化が成功すること。
    EXPECT_EQ(nullptr, plain_records);       // [確認_正常系] - 受信ウィンドウが、再送の記録を持たないこと。
    EXPECT_EQ(nullptr, plain_requesters);    // [確認_正常系] - 受信ウィンドウが、相手の識別子の領域を持たないこと。
    EXPECT_EQ(POTR_OK, send_ret);            // [確認_正常系] - 再送しない送信ウィンドウの初期化が成功すること。
    EXPECT_EQ(nullptr, send_records);        // [確認_正常系] - 再送しない送信ウィンドウが、再送の記録を持たないこと。
    EXPECT_EQ(POTR_OK, push_ret);            // [確認_正常系] - 再送しない送信ウィンドウへ登録できること。
    EXPECT_EQ(POTR_OK, get_ret);             // [確認_正常系] - 登録したパケットを取得できること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, mark_ret); // [確認_異常系] - 印を付ける処理の戻り値が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(nullptr, send_record);         // [確認_異常系] - 再送を記録しても、記録がないこと。
    EXPECT_EQ(POTR_OK, resendable_ret);      // [確認_正常系] - 再送する送信ウィンドウの初期化が成功すること。
    EXPECT_NE(nullptr, first_records);       // [確認_正常系] - 再送する送信ウィンドウが、再送の記録を持つこと。
    EXPECT_NE(nullptr, first_requesters);    // [確認_正常系] - 再送する送信ウィンドウが、相手の識別子の領域を持つこと。
    EXPECT_EQ(POTR_OK, again_ret);           // [確認_正常系] - 初期化し直しが成功すること。
    EXPECT_EQ(first_records, win.resend_records); // [確認_正常系] - 再送の記録の領域を確保し直さないこと。
}
// [サブ手順参照 名前=windowTest.TearDown]

// 再送の記録の領域を確保できない場合に、確保済みの領域をすべて解放してメモリ不足を返すことの確認
TEST_F(windowTest, sendInitReleasesBuffersWhenResendRecordsAreUnavailable)
{
    // Arrange
    // [サブ手順参照 名前=windowTest.SetUp]
    NiceMock<Mock_cplat> mock_cplat;

    // [状態] - 相手の識別子の領域を求める cplat_calloc() だけ nullptr を返し、ほかは実際の処理で確保するように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_calloc(_, _))
        .WillByDefault(
            [](size_t count, size_t size)
            {
                const bool fails = size == sizeof(potr_internal_packet_session_hdr);

                return fails ? nullptr : delegate_real_cplat_calloc(count, size);
            });

    // Pre-Assert

    // Act
    // [手順] - can_resend に 1 を指定して potr_internal_window_send_init() を呼び出す。
    const int actual_ret = potr_internal_window_send_init(&win, 0U, 4U, 16U, 1);

    // Assert
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, actual_ret); // [確認_異常系] - 戻り値が POTR_ERR_OUT_OF_MEMORY であること。
    EXPECT_EQ(nullptr, win.packets);               // [確認_異常系] - パケット バッファーを残さないこと。
    EXPECT_EQ(nullptr, win.resend_records);        // [確認_異常系] - 再送の記録の領域を残さないこと。
}
// [サブ手順参照 名前=windowTest.TearDown]
