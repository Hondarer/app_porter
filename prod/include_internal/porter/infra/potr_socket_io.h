/**
 *******************************************************************************
 *  @file           potr_socket_io.h
 *  @brief          非ブロッキング ソケット通信と TCP 接続世代の制御ヘルパーを宣言します。
 *  @author         Tetsuo Honda
 *  @date           2026/11/24
 *  @version        1.0.0
 *
 *  cplat の解除できるソケット待機 (`cplat_socket_watch`、`cplat_socket_wait_cancel`) を用いた
 *  UDP/TCP 共通送信ヘルパー、TCP フレーム読み取り状態機械、TCP close の絶対期限管理、
 *  および TCP 接続世代の閉じる要求・解放処理を提供します。\n
 *  有効な解除オブジェクトへの `cplat_socket_wait_cancel_signal()` は常に `CPLAT_OK` を返し、
 *  OS 通知が失敗しても待機側の最大 50 [ms] の内部間隔で解除を検出します。\n
 *  Windows の登録 (`cplat_socket_watch`) は登録ごとに 3 つの手動リセット イベントとロックを持ち、
 *  内部スレッドを生成しません。\n
 *  送信可能の待機 (`cplat_socket_watch_wait_writable()`) が `CPLAT_OK` を返しても、
 *  切断やエラーの場合があるため送信成功とは扱わず、必ず実際の送信を再試行して結果を判定します。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *  @hideincludedbygraph
 *
 *******************************************************************************
 */

/*
 * このヘッダーは多数のソース ファイルから参照されるため、
 * @hideincludedbygraph によって "Included by" グラフを無効にする。
 */

#ifndef POTR_INFRA_SOCKET_IO_H
#define POTR_INFRA_SOCKET_IO_H

#include <stddef.h>
#include <stdint.h>

#include <cplat/base/error.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <porter/potr_context.h>

/** UDP 送信可能待機の絶対期限 [ms]。再試行しても延長しません。 */
#define POTR_UDP_SEND_TIMEOUT_MS 100U

/** TCP 送信可能待機の 1 回の待機上限 [ms]。後から公開される close 期限を検出するために用います。 */
#define POTR_TCP_SEND_WAIT_SLICE_MS 100U

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
     *  @brief          TCP フレーム読み取りの中間状態を保持します。
     *
     *  非ブロッキング受信でヘッダーまたはペイロードの一部だけを受信した位置を保持し、
     *  `CPLAT_ERR_WOULD_BLOCK` で待機へ戻ってもフレームを途切れさせません。\n
     *  ヘッダーの完了直後にペイロード長の上限を検証します。
     */
    typedef struct potr_internal_tcp_frame_reader
    {
        size_t received;      /**< 現在のフレームで読み取り済みの総バイト数。 */
        size_t expected;      /**< 現在の段階の目標総バイト数 (ヘッダー段階はヘッダー長、本文段階はフレーム全長)。 */
        uint16_t payload_size; /**< ヘッダー完了後に抽出したペイロード長 [byte]。 */
        uint16_t header_done; /**< ヘッダー読み取り完了フラグ (1: 完了, 0: 未完了)。 */
        uint32_t _pad;        /**< パディング。 */
    } potr_internal_tcp_frame_reader;

    /**
     *  @brief          サービスを閉じる絶対期限を公開します (未公開の場合のみ)。
     *  @param[in,out]  ctx セッション コンテキスト。NULL は無処理。
     *
     *  単調時刻に close_timeout を加えた絶対期限を一度だけ計算して公開します。\n
     *  すでに公開済みの場合は上書きせず、各段階へ同じ期限を引き継ぎます。\n
     *  ロックを取得しません。
     *
     *  @pre            サービスを閉じるスレッドだけが呼び出します。
     */
    extern void potr_internal_close_deadline_publish(potr_context *ctx);

    /**
     *  @brief          サービスを閉じる絶対期限までの残り時間を取得します。
     *  @param[in,out]  ctx              セッション コンテキスト。NULL は不可。
     *  @param[out]     has_deadline_out 期限が公開済みなら 1、未公開なら 0。NULL 可。
     *  @param[out]     remaining_out 残り時間。未期限時は無期限、期限超過時は 0。NULL 可。
     *  @retval         POTR_OK          期限未公開、または期限内です。
     *  @retval         POTR_ERR_TIMEOUT 期限を超過しました。
     *  @retval         POTR_ERR_IO      単調時刻の取得に失敗し、期限を判定できません。
     *  @retval         POTR_ERR_INVALID_ARGUMENT ctx が NULL です。
     *
     *  呼び出し元は、`POTR_OK` 以外を受け取った場合に、待機または書き込みを打ち切ります。\n
     *  期限の公開後に `POTR_OK` 以外を返す場合は、打ち切りを `close_timed_out` へ記録します。
     *  サービスを閉じる処理は、この記録で戻り値を `POTR_ERR_TIMEOUT` にします。
     *
     *  @par            スレッド セーフ
     *  ロックを取得しないため、どのロックを保持していても、どのスレッドからも呼び出せます。
     */
    extern int potr_internal_close_remaining(potr_context *ctx, int *has_deadline_out, cplat_timespan *remaining_out);

    /**
     *  @brief          サービスを閉じる絶対期限を過ぎたかを返します。
     *  @param[in]      ctx セッション コンテキスト。NULL は不可。
     *  @return         期限を公開済みで、過ぎている場合、または期限を判定できない場合は 1、それ以外は 0。
     *
     *  potr_internal_close_remaining() と違い、打ち切りを `close_timed_out` へ記録しません。\n
     *  相手ごとの送出を途中でやめるかを調べるために使います。やめた後に、届いたことの確認が済んでいれば、
     *  期限の超過にはしないためです。
     *
     *  @par            スレッド セーフ
     *  ロックを取得しないため、どのロックを保持していても、どのスレッドからも呼び出せます。
     */
    extern int potr_internal_close_is_expired(const potr_context *ctx);

    /**
     *  @brief          指定経路の TCP 接続世代へ閉じる要求を発行します。
     *  @param[in,out]  ctx        セッション コンテキスト。NULL は無処理。
     *  @param[in]      path_idx   パス インデックス。範囲外は無処理。
     *  @param[in]      generation 対象の世代番号。0 を指定した場合は公開中の任意の世代を対象とします。
     *
     *  `tcp_lifecycle_mutex[path_idx]` の下で対象世代を確認し、閉じる途中の状態と `running[path_idx] = 0`
     *  を設定してから、その世代の `tcp_conn_cancel[path_idx]` へ解除を通知します。\n
     *  `tcp_send_mutex[path_idx]` を取得せず、ソケットの shutdown / detach / close を行いません。\n
     *  重複要求や古い世代への要求は無害に無視します。
     *
     *  @par            スレッド セーフ
     *  受信、送信、ヘルス チェック、サービス終了のどのスレッドからも呼び出せます。
     */
    extern void potr_internal_tcp_conn_request_close(potr_context *ctx, int path_idx, uint64_t generation);

    /**
     *  @brief          全経路の公開中 TCP 接続世代へ閉じる要求を発行します。
     *  @param[in,out]  ctx セッション コンテキスト。NULL は無処理。
     */
    extern void potr_internal_tcp_conn_request_close_all(potr_context *ctx);

    /**
     *  @brief          公開前の接続の準備、accept、再接続の待機を中断します。
     *  @param[in,out]  ctx セッション コンテキスト。NULL は無処理。
     *
     *  全経路の `tcp_connect_cancel` へ解除を通知し、`tcp_state_cv` で待つスレッドを起こします。\n
     *  公開済みの接続は、FIN の手順に使うため変更しません。\n
     *  `tcp_state_mutex` を取得します。末端のロックを保持したまま呼び出さないでください。
     *
     *  @pre            `close_requested` と `tcp_publish_stopped` を設定してから呼び出します。
     *
     *  @par            スレッド セーフ
     *  複数回の呼び出しは無害です。
     */
    extern void potr_internal_tcp_connect_prep_stop(potr_context *ctx);

    /**
     *  @brief          指定経路の TCP 接続世代を公開解除し、watch の detach、socket の close、cancel の破棄を行います。
     *  @param[in,out]  ctx        セッション コンテキスト。NULL は無処理。
     *  @param[in]      path_idx   パス インデックス。範囲外は無処理。
     *  @param[in]      generation 解放する世代番号。0 は無処理。
     *
     *  `tcp_send_mutex[path_idx]`、`tcp_lifecycle_mutex[path_idx]` の順で取得して送信側の使用完了を確定し、
     *  公開ポインターを無効化してから detach、close、cancel の破棄を行います。
     *  potr_internal_tcp_conn_set_drain_all() で設定した世代では、detach と close を行わず、ソケットを
     *  potr_internal_tcp_conn_drain() へ引き継ぎます。設定した可能性がある場合は、続けて
     *  potr_internal_tcp_conn_drain() を呼び出してください。
     *
     *  @pre            経路 `path_idx` の接続管理スレッドだけが、当該世代の受信スレッドとヘルス チェック スレッドの
     *                  終了待ち完了後に呼び出します。
     */
    extern void potr_internal_tcp_conn_release(potr_context *ctx, int path_idx, uint64_t generation);

    /**
     *  @brief          公開中のすべての TCP 接続について、閉じる前に相手が閉じるまで読むかを設定します。
     *  @param[in,out]  ctx     セッション コンテキスト。NULL は許可しません。
     *  @param[in]      enabled 0 以外: 読む。0: 読まずに閉じる。
     *
     *  設定は、呼び出した時点で公開中の世代だけに働きます。設定した世代を potr_internal_tcp_conn_release() で解放すると、
     *  ソケットを閉じずに、potr_internal_tcp_conn_drain() へ引き継ぎます。
     *
     *  @pre            tcp_lifecycle_mutex を保持せずに呼び出してください。閉じる要求より先に呼び出してください。
     */
    extern void potr_internal_tcp_conn_set_drain_all(potr_context *ctx, int enabled);

    /**
     *  @brief          potr_internal_tcp_conn_release() が引き継いだソケットを、相手が閉じるまで読んで捨ててから閉じます。
     *  @param[in,out]  ctx      セッション コンテキスト。NULL は許可しません。
     *  @param[in]      path_idx パス インデックス。
     *
     *  引き継いだソケットがない場合は、何もしません。次のいずれかの場合は、相手が閉じるのを待たずに閉じます。
     *
     *  - 呼び出しから close_timeout が経過した場合。0 秒の場合は、1 度も読まずに閉じます。
     *  - 自局の閉じる処理の期限に達した場合。
     *  - 経路を閉塞した場合、またはサービスを続けられない異常が起きた場合。
     *
     *  @pre            経路 `path_idx` の接続管理スレッドだけが、ロックを保持せずに呼び出します。
     *                  待つ間に切断の通知と送信の結果を遅らせないように、接続の終わりの処理を済ませてから呼び出してください。
     */
    extern void potr_internal_tcp_conn_drain(potr_context *ctx, int path_idx);

    /**
     *  @brief          登録済み UDP ソケットへデータグラムを全量送信します。
     *  @param[in,out]  ctx        セッション コンテキスト。
     *  @param[in]      path_idx   送信経路インデックス。
     *  @param[in]      buf        送信データ。
     *  @param[in]      size       送信データのバイト数。
     *  @param[in]      endpoint   送信先エンドポイント。
     *  @param[out]     detail_out 失敗時の詳細エラー格納先。NULL 可。
     *  @retval         POTR_OK                 全量の送信に成功しました。
     *  @retval         POTR_ERR_TIMEOUT        100 [ms] の絶対期限内に送信できませんでした。
     *  @retval         POTR_ERR_CANCELED       `recv_cancel` により待機が解除されました。
     *  @retval         POTR_ERR_IO             短い送信、または OS の送信失敗が発生しました。
     *  @retval         POTR_ERR_BLOCKED        宛先への送出を閉塞しています。何も送りません。
     *  @retval         POTR_ERR_INVALID_ARGUMENT 引数が不正です。
     *
     *  `udp_send_mutex[path_idx]` で送信と送信可能待機を直列化します。\n
     *  閉塞の判定も同じロックの中で行うため、閉塞の記録を加えた後に始まる送出は、すべて `POTR_ERR_BLOCKED` となります。\n
     *  `CPLAT_ERR_WOULD_BLOCK` の場合は最初の試行から 100 [ms] の絶対期限内で待機と再試行を繰り返し、
     *  期限を延長しません。短い送信は `POTR_ERR_IO` とし、残りを別データグラムとして送りません。\n
     *  サービスを閉じる期限を過ぎた後は、送信を 1 回試み、空きがなければ待たずに `POTR_ERR_TIMEOUT` を返します。
     *  FIN の送信には、期限の後も空きを待つ potr_internal_udp_sendto_fin() を使います。\n
     *  送信の失敗と回復は、potr_internal_udp_send_refusal_note() で診断ログに残します。
     */
    extern int potr_internal_udp_sendto(potr_context *ctx, int path_idx, const void *buf, size_t size,
                                        const cplat_ipv4_endpoint *endpoint, cplat_error *detail_out);

    /**
     *  @brief          終了を知らせる FIN のデータグラムを送信します。
     *  @param[in,out]  ctx        セッション コンテキスト。
     *  @param[in]      path_idx   送信経路インデックス。
     *  @param[in]      buf        送信データ。
     *  @param[in]      size       送信データのバイト数。
     *  @param[in]      endpoint   送信先エンドポイント。
     *  @return         potr_internal_udp_sendto() と同じです。
     *
     *  サービスを閉じる期限を過ぎた後も、potr_internal_udp_sendto() の期限の前と同じく、
     *  1 つのデータグラムにつき最大 100 [ms] まで送信の空きを待ちます。
     */
    extern int potr_internal_udp_sendto_fin(potr_context *ctx, int path_idx, const void *buf, size_t size,
                                            const cplat_ipv4_endpoint *endpoint);

    /**
     *  @brief          閉塞している宛先へ、閉塞を知らせる FIN のデータグラムを送信します。
     *  @param[in,out]  ctx        セッション コンテキスト。
     *  @param[in]      path_idx   送信経路インデックス。
     *  @param[in]      buf        送信データ。
     *  @param[in]      size       送信データのバイト数。
     *  @param[in]      endpoint   送信先エンドポイント。
     *  @return         potr_internal_udp_sendto() と同じです。ただし、閉塞の判定を行わないため、`POTR_ERR_BLOCKED` は返しません。
     *
     *  閉塞の記録を加えた後に、最後のパケットとして FIN を送るために使います。
     */
    extern int potr_internal_udp_sendto_block_fin(potr_context *ctx, int path_idx, const void *buf, size_t size,
                                                  const cplat_ipv4_endpoint *endpoint);

    /**
     *  @brief          登録済み UDP ソケットから、複数のデータグラムを 1 回の一括の送信で送ります。
     *  @param[in,out]  ctx         セッション コンテキスト。
     *  @param[in]      path_idx    送信経路インデックス。
     *  @param[in]      datagrams   送信するデータグラムの配列。各要素の `buf` と `endpoint` は NULL 不可。
     *  @param[in]      count       `datagrams` の要素数。1 以上 `CPLAT_SOCKET_SENDTO_MULTI_MAX` 以下。
     *  @param[out]     results_out 各データグラムの結果の格納先 (要素数 `count`)。
     *  @retval         POTR_OK                 引数が正しく、各データグラムの結果を `results_out` に格納しました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT 引数が不正です。何も送らず、`results_out` を変更しません。
     *
     *  `udp_send_mutex[path_idx]` を呼び出しの全体で保持し、`cplat_socket_watch_sendto_multi()` で先頭から送ります。\n
     *  `results_out` の各要素は、次のいずれかです。
     *
     *  Table: results_out の各要素の値
     *
     *  | 値                  | 意味                                                                 |
     *  | ------------------- | -------------------------------------------------------------------- |
     *  | `POTR_OK`           | 全量を送りました。                                                   |
     *  | `POTR_ERR_TIMEOUT`  | 期限内に送信可能になりませんでした。                                 |
     *  | `POTR_ERR_CANCELED` | `recv_cancel` により待機が解除されました。                           |
     *  | `POTR_ERR_IO`       | 短い送信、OS の送信失敗、未登録のソケットのいずれかです。            |
     *  | `POTR_ERR_BLOCKED`  | 宛先への送出を閉塞しているため、送りませんでした。                   |
     *
     *  閉塞している宛先が含まれる場合は、残りのデータグラムを、先頭から順に 1 個ずつの送信で送ります。\n
     *  一括の送信で送信の空きがない場合 (`CPLAT_ERR_WOULD_BLOCK`) は、`potr_internal_udp_sendto()` と同じく、
     *  最初の試行から 100 [ms] の絶対期限内で送信可能を待ち、まだ送っていない先頭から送り直します。
     *  期限の超過と解除では、残りのデータグラムすべてに同じ結果を格納します。\n
     *  一括の送信が一部だけを送って戻った場合は、送れなかった残りのデータグラムを、
     *  先頭から順に 1 個ずつの送信で 1 回ずつ試みます。一括の送信は途中で失敗した理由を返さないためです。
     *  先頭のデータグラムが OS の送信失敗となった場合は、その結果を格納し、続くデータグラムを同じく 1 個ずつ試みます。
     *  1 個ずつの送信の待機と期限の規則は `potr_internal_udp_sendto()` と同じで、期限はデータグラムごとに数えます。\n
     *  送信の失敗と回復は、データグラムごとに、`potr_internal_udp_sendto()` と同じく診断ログに残します。
     */
    extern int potr_internal_udp_sendto_multi(potr_context *ctx, int path_idx, const cplat_socket_datagram *datagrams,
                                              size_t count, int *results_out);

    /**
     *  @brief          送信用ロック保持下で、指定経路の TCP 接続へ全量送信します。
     *  @param[in,out]  ctx        セッション コンテキスト。
     *  @param[in]      path_idx   送信経路インデックス。
     *  @param[in]      buf        送信データ。
     *  @param[in]      size       送信データのバイト数。
     *  @param[out]     sent_out   送信済みバイト数の格納先 (失敗時も途中送信数を格納)。NULL 可。
     *  @param[out]     detail_out 失敗時の詳細エラー格納先。NULL 可。
     *  @retval         POTR_OK               全量を送信しました。
     *  @retval         POTR_ERR_DISCONNECTED 未接続または閉じる途中です。
     *  @retval         POTR_ERR_CANCELED     世代の解除通知を受けました。
     *  @retval         POTR_ERR_TIMEOUT      TCP close の絶対期限を超過しました。
     *  @retval         POTR_ERR_IO           OS の送信失敗が発生しました。
     *
     *  各反復で世代の停止状態と close の絶対期限を確認し、1 回の送信可能待機は最大 100 [ms] とします。\n
     *  送信失敗・解除・期限超過時は、対象世代へ `potr_internal_tcp_conn_request_close()` を発行します。
     *
     *  @pre            呼び出し元が `tcp_send_mutex[path_idx]` を保持していること。
     */
    extern int potr_internal_tcp_send_all_locked(potr_context *ctx, int path_idx, const void *buf, size_t size,
                                                 size_t *sent_out, cplat_error *detail_out);

    /**
     *  @brief          `tcp_send_mutex[path_idx]` を取得して指定経路の TCP 接続へ全量送信します。
     *  @param[in,out]  ctx        セッション コンテキスト。
     *  @param[in]      path_idx   送信経路インデックス。
     *  @param[in]      buf        送信データ。
     *  @param[in]      size       送信データのバイト数。
     *  @param[out]     sent_out   送信済みバイト数の格納先。NULL 可。
     *  @param[out]     detail_out 失敗時の詳細エラー格納先。NULL 可。
     *  @return         `potr_internal_tcp_send_all_locked()` と同じ結果コードを返します。
     */
    extern int potr_internal_tcp_send_all(potr_context *ctx, int path_idx, const void *buf, size_t size,
                                          size_t *sent_out, cplat_error *detail_out);

    /**
     *  @brief          送信用ロック保持下で、閉塞している経路の TCP 接続へ、閉塞を知らせる FIN を書き込みます。
     *  @param[in,out]  ctx        セッション コンテキスト。
     *  @param[in]      path_idx   送信経路インデックス。
     *  @param[in]      buf        送信データ。
     *  @param[in]      size       送信データのバイト数。
     *  @retval         POTR_OK                 全量を書き込みました。
     *  @retval         POTR_ERR_DISCONNECTED   接続がないか、閉じる要求が出ています。何も書き込みません。
     *  @retval         POTR_ERR_IO             一部しか書き込めないか、OS の送信が失敗しました。
     *
     *  閉塞の判定を行わず、送信可能になるのを待ちません。呼び出した後は、結果にかかわらず接続を閉じてください。
     */
    extern int potr_internal_tcp_send_block_fin_locked(potr_context *ctx, int path_idx, const void *buf, size_t size);

    /**
     *  @brief          指定経路の TCP 接続に送信バッファーの空きがあるかを無待機で確認します。
     *  @param[in,out]  ctx      セッション コンテキスト。
     *  @param[in]      path_idx 確認する経路インデックス。
     *  @retval         POTR_OK               送信可能 (または続く送信で結果を判定すべき状態) です。
     *  @retval         POTR_ERR_TIMEOUT      送信バッファーに空きがありません。
     *  @retval         POTR_ERR_CANCELED     解除が通知されています。
     *  @retval         POTR_ERR_DISCONNECTED 未接続または閉じる途中です。
     *
     *  `tcp_send_mutex[path_idx]` の下で送信可能かを待たずに確認します。
     */
    extern int potr_internal_tcp_check_writable(potr_context *ctx, int path_idx);

    /**
     *  @brief          ソケットへ渡せた長さを、送信の速さの制限の残量から差し引きます。
     *
     *  制限しないサービスでは何もしません。\n
     *  本ヘッダーの送信の関数は、本関数を内部で呼び出します。`ctx` の経路を公開する前の TCP の接続へ直接書き込む処理だけが、
     *  書き込みの後に呼び出してください。\n
     *  単調時刻を取得できない場合は、送ってよい量を求められなくなるため、サービスを異常終了とします。
     *
     *  @param[in,out]  ctx  セッション コンテキスト。
     *  @param[in]      size 渡せた長さ [byte]。パケットの種類を問いません。
     */
    extern void potr_internal_count_sent_size(potr_context *ctx, size_t size);

    /**
     *  @brief          TCP フレーム読み取り状態を初期化します。
     *  @param[out]     reader 初期化する読み取り状態。NULL は無処理。
     */
    extern void potr_internal_tcp_frame_reader_reset(potr_internal_tcp_frame_reader *reader);

    /**
     *  @brief          登録済み TCP ソケットから単発受信を行い、フレーム読み取り状態を 1 段階進めます。
     *  @param[in,out]  reader       フレーム読み取り状態。NULL は不可。
     *  @param[in]      fd           対象の接続済みソケット。
     *  @param[in,out]  buf          フレーム格納バッファー (ヘッダー + ペイロード)。NULL は不可。
     *  @param[in]      max_buf      `buf` の容量 [byte]。`POTR_PACKET_HEADER_SIZE` 以上であること。
     *  @param[out]     complete_out 1 フレーム読み取り完了なら 1、継続中なら 0。NULL は不可。
     *  @param[out]     detail_out   失敗時の詳細エラー格納先。NULL 可。
     *  @retval         POTR_OK               受信を進めたか、`CPLAT_ERR_WOULD_BLOCK` で待機へ戻る状態です。
     *  @retval         POTR_ERR_EOF          相手が切断しました。
     *  @retval         POTR_ERR_PROTOCOL     ペイロード長が `max_buf` を超えています。
     *  @retval         POTR_ERR_IO           OS の受信失敗が発生しました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT 引数が不正です。
     */
    extern int potr_internal_tcp_frame_reader_step(potr_internal_tcp_frame_reader *reader, cplat_socket fd,
                                                   uint8_t *buf, size_t max_buf, int *complete_out,
                                                   cplat_error *detail_out);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_INFRA_SOCKET_IO_H */
