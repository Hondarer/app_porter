/**
 *******************************************************************************
 *  @file           porter_test_peers.h
 *  @brief          porter-test が参加者の役割で認識した相手の一覧を宣言します。
 *  @author         Tetsuo Honda
 *  @date           2026/12/27
 *  @version        1.0.0
 *
 *  名簿の固定の相手と、接続と切断の通知で認識した相手を、`peer_id` ごとに 1 件ずつ保持します。\n
 *  受信コールバックのスレッドと、対話コマンドを処理するスレッドの両方から使うため、内部のロックで直列化します。
 *
 *  一覧は、@ref porter_test_peers_begin から @ref porter_test_peers_end までの間だけ有効です。
 *  有効でない間に通知を渡すと、相手を区別しない通信種別の通知として扱います。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *******************************************************************************
 */

#ifndef PORTER_TEST_PEERS_PRIVATE_H
#define PORTER_TEST_PEERS_PRIVATE_H

#include <porter.h>
#include <stddef.h>
#include <stdint.h>

/** 相手の表記を格納する配列の大きさ [byte] (終端 NUL を含む)。`<member_id>@<address>` と `peer_id` が収まる大きさです。 */
#define PORTER_TEST_PEER_TEXT_SIZE 160U

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /** burst のメッセージを受けた側の集計です。 */
    typedef struct porter_test_burst_receive
    {
        uint32_t expected_total; /**< 先頭のメッセージが示す総件数。 */
        uint32_t next_sequence;  /**< 次に期待する通し番号。 */
        uint32_t received;       /**< 受けた件数。 */
        uint32_t out_of_order;   /**< 期待した通し番号と一致しなかった件数。 */
    } porter_test_burst_receive;

    /** 認識した相手 1 件です。 */
    typedef struct porter_test_peer
    {
        potr_peer_id peer_id;            /**< 相手の識別子。 */
        potr_peer_info info;             /**< メンバー ID と、経路ごとのアドレス。has_info が 0 の場合は使いません。 */
        porter_test_burst_receive burst; /**< この相手から受けた burst の集計。 */
        int has_info;                    /**< info を取得できたかどうか。 */
        int is_fixed;                    /**< 名簿の固定の相手かどうか。 */
        int is_connected;                /**< 接続の通知を受け、切断の通知を受けていないかどうか。 */
        int pad;                         /**< 明示的アラインメント */
    } porter_test_peer;

    /**
     *  @brief          burst のメッセージ 1 件を集計に加えます。
     *  @param[in,out]  receive     集計。
     *  @param[in]      sequence    メッセージの通し番号 (0 始まり)。
     *  @param[in]      total       メッセージが示す総件数。
     *
     *  通し番号 0 のメッセージで集計を初期化します。\n
     *  期待した通し番号と一致しない場合は out_of_order を数え、受けた通し番号の次を期待し直します。
     */
    void porter_test_burst_receive_add(porter_test_burst_receive *receive, uint32_t sequence, uint32_t total);

    /**
     *  @brief          相手の一覧を空にし、サービスを開く前の状態にします。
     *  @return         成功時は `CPLAT_OK`、ロックを用意できない場合は、その結果コードを返します。
     *
     *  サービスを開く関数が戻る前に通知が届くことがあるため、サービスを開く前に呼び出します。
     */
    int porter_test_peers_begin(void);

    /**
     *  @brief          開いたサービスのハンドルを渡し、名簿の固定の相手を一覧に加えます。
     *  @param[in]      handle  開いたサービスのハンドル。
     *  @return         成功時は `CPLAT_OK`、一覧の領域を確保できない場合は `CPLAT_ERR_OUT_OF_MEMORY` を返します。\n
     *                  失敗した場合も、加えられた分の一覧と、以後の通知の処理は使えます。
     */
    int porter_test_peers_set_handle(potr_context *handle);

    /**
     *  @brief          相手の一覧を破棄します。
     *
     *  サービスを閉じた後か、開く処理に失敗した後に呼び出します。@ref porter_test_peers_begin の前にも呼び出せます。
     */
    void porter_test_peers_end(void);

    /**
     *  @brief          通知の対象の相手を一覧に反映し、表示に使う相手の表記を返します。
     *  @param[in]      peer_id     通知の対象の相手。
     *  @param[in]      event       イベント種別。
     *  @param[out]     label       表示の行に差し込む文字列 (`[メンバー 2 peer_id=1] ` の形。末尾に空白を含む) の格納先。\n
     *                              一覧が有効でない場合と、peer_id が `POTR_PEER_NA` の場合は、空文字列を格納します。\n
     *                              メンバー ID を取得できない場合は、メンバー ID の位置に `?` を入れます。
     *  @param[in]      label_size  label の容量 [byte]。@ref PORTER_TEST_PEER_TEXT_SIZE 以上を指定します。
     *
     *  受信コールバックから呼び出します。サービスを開く関数がまだ戻っていない場合は、ハンドルが渡されるまで最長 1 秒待ちます。
     */
    void porter_test_peers_note_event(potr_peer_id peer_id, potr_event event, char *label, size_t label_size);

    /**
     *  @brief          相手ごとの burst の集計に、メッセージ 1 件を加えます。
     *  @param[in]      peer_id     送信元の相手。
     *  @param[in]      sequence    メッセージの通し番号 (0 始まり)。
     *  @param[in]      total       メッセージが示す総件数。
     *  @param[out]     peer_out    加えた後の相手の内容の格納先。
     *  @return         成功時は `CPLAT_OK`、一覧にない相手の場合は `CPLAT_ERR_NOT_FOUND` を返します。
     */
    int porter_test_peers_add_burst(potr_peer_id peer_id, uint32_t sequence, uint32_t total,
                                    porter_test_peer *peer_out);

    /**
     *  @brief          相手 1 件の内容を取得します。
     *  @param[in]      peer_id     対象の相手。
     *  @param[out]     peer_out    内容の格納先。
     *  @return         成功時は `CPLAT_OK`、一覧にない相手の場合は `CPLAT_ERR_NOT_FOUND` を返します。
     */
    int porter_test_peers_get(potr_peer_id peer_id, porter_test_peer *peer_out);

    /**
     *  @brief          相手の一覧の件数を返します。
     *  @return         件数を返します。
     */
    size_t porter_test_peers_count(void);

    /**
     *  @brief          相手の一覧の写しを取得します。
     *  @param[out]     peers_out   写しの配列の格納先。呼び出し元が `cplat_free()` で解放します。0 件の場合は NULL です。
     *  @param[out]     count_out   件数の格納先。
     *  @return         成功時は `CPLAT_OK`、写しの領域を確保できない場合は `CPLAT_ERR_OUT_OF_MEMORY` を返します。
     *
     *  並びは、名簿の固定の相手、認識した範囲の端局の順です。経路ごとのアドレスは、取得した時点の値です。
     *  ピアの記録が解放された相手は、最後に取得したアドレスのままです。
     */
    int porter_test_peers_snapshot(porter_test_peer **peers_out, size_t *count_out);

    /**
     *  @brief          メンバー ID とアドレスから、認識した範囲の端局を探します。
     *  @param[in]      member_id   範囲のメンバーの ID。
     *  @param[in]      address     端局の IPv4 アドレス。どの経路のアドレスでも指定できます。
     *  @param[out]     peer_id_out 見つけた相手の識別子の格納先。
     *  @return         成功時は `CPLAT_OK`、認識した範囲の端局がない場合は `CPLAT_ERR_NOT_FOUND` を返します。
     *
     *  一致する相手が複数ある場合は、接続中の相手を優先します。
     */
    int porter_test_peers_find_station(uint32_t member_id, const char *address, potr_peer_id *peer_id_out);

    /**
     *  @brief          相手を、対話コマンドの `<peer>` の書式で書き込みます。
     *  @param[out]     dest        書き込み先。
     *  @param[in]      dest_size   dest の容量 [byte]。@ref PORTER_TEST_PEER_TEXT_SIZE 以上を指定します。
     *  @param[in]      peer        相手。
     *
     *  固定の相手はメンバー ID、範囲の端局は `<member_id>@<address>` です。範囲の端局のアドレスは、番号が最も小さい経路のものです。\n
     *  メンバー ID を取得できていない場合は `?` です。
     */
    void porter_test_peer_format(char *dest, size_t dest_size, const porter_test_peer *peer);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* PORTER_TEST_PEERS_PRIVATE_H */
