/**
 *******************************************************************************
 *  @file           potr_peer_table.h
 *  @brief          N:1 モード用ピア テーブルを管理する内部 API を提供します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/23
 *  @version        1.0.0
 *
 *  POTR_TYPE_UNICAST_BIDIR の N:1 モード (src 情報省略) において、
 *  複数クライアント ピアの状態を管理するユーティリティです。\n
 *  is_multi_peer == 1 のときのみ有効。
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

#ifndef POTR_PEER_TABLE_H
#define POTR_PEER_TABLE_H

#include <porter/porter_result.h>
#include <porter/porter_type.h>

#include <porter/potr_context.h>
#include <porter/protocol/packet.h>

/**
 *  @brief          ピアの数が上限 (max_peers) に達しているかを返します。
 *  @param[in]      ctx  セッション コンテキスト。NULL は許可しません。
 *  @return         上限に達していて、新しいピアを作成できない場合は 1、それ以外は 0。
 *                  失敗モードのない述語のため共通結果コードの適用対象外。
 *
 *  ピアの作成に失敗しても、ピアの数は変わりません。作成に失敗した後に呼び出すと、上限による失敗と、
 *  資源の確保の失敗を区別できます。呼び出し元は peers_mutex を取得してから呼び出すこと。
 */
static inline int potr_internal_peer_table_is_full(const potr_context *ctx)
{
    return ctx->n_peers >= ctx->max_peers;
}

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
     *  @brief  ピアの全パスへ FIN パケットを送信します。
     *
     *  ピアの dest_addr[] に対して FIN パケットを直接 sendto します。\\n
     *  呼び出し元は peers_mutex を取得してから呼び出すこと。
     *
     *  @param[in,out]  ctx     セッション コンテキスト。
     *  @param[in]      peer    FIN を送信するピア コンテキスト。
     */
    extern void potr_internal_peer_send_fin(potr_context *ctx, potr_internal_peer_context *peer);

    /**
     *  @brief  全アクティブ ピアへ FIN パケットを送信します。
     *
     *  peers_mutex を取得して全アクティブ ピアへ FIN を送信します。\n
     *  ピア テーブルと各ピアのリソースは解放しません。
     *
     *  @param[in,out]  ctx     セッション コンテキスト。
     */
    extern void potr_internal_peer_table_send_fin(potr_context *ctx);

    /**
     *  @brief  ピア テーブルを初期化します。
     *
     *  ctx->peers を max_peers 分確保し、peers_mutex を初期化します。\n
     *  ctx->max_peers, ctx->n_peers, ctx->next_peer_id を設定します。
     *
     *  @param[in,out]  ctx         セッション コンテキスト。
     *  @retval         POTR_OK                 初期化に成功しました。
     *  @retval         POTR_ERR_OUT_OF_MEMORY  ピア テーブルを確保できません。
     *  @retval         POTR_ERR_UNKNOWN        同期資源を生成できません。
     *  @note           失敗時は生成済みテーブルを回収します。成功時の資源はコンテキストが所有します。
     */
    extern int potr_internal_peer_table_init(potr_context *ctx);

    /**
     *  @brief  ピア テーブルを破棄します。
     *
     *  全アクティブ ピアのリソースと peers_mutex を解放します。\n
     *  呼び出し前にピア テーブルを参照する全スレッドを停止すること。\n
     *  FIN の送信は呼び出し元が行うこと (本関数は送信しない)。
     *
     *  @param[in,out]  ctx         セッション コンテキスト。
     */
    extern void potr_internal_peer_table_dispose(potr_context *ctx);

    /**
     *  @brief  session_triplet でピアを検索します。
     *
     *  ピア テーブルを線形探索し、session_id / セッション開始時刻が
     *  一致するアクティブなエントリを返します。\n
     *  呼び出し元は peers_mutex を取得してから呼び出すこと。
     *
     *  @param[in]  ctx         セッション コンテキスト。
     *  @param[in]  session_id  ピアのセッション識別子。
     *  @param[in]  session_ts  ピアのセッション開始時刻。
     *  @return     見つかった場合はピア コンテキストへのポインター、見つからない場合は NULL。
     */
    extern potr_internal_peer_context *potr_internal_peer_find_by_session(const potr_context *ctx, uint32_t session_id,
                                                                          const cplat_utc_time *session_ts);

    /**
     *  @brief  peer_id でピアを検索します。
     *
     *  呼び出し元は peers_mutex を取得してから呼び出すこと。
     *
     *  @param[in]  ctx     セッション コンテキスト。
     *  @param[in]  peer_id 検索するピア ID。
     *  @return     見つかった場合はピア コンテキストへのポインター、見つからない場合は NULL。
     */
    extern potr_internal_peer_context *potr_internal_peer_find_by_id(const potr_context *ctx, potr_peer_id peer_id);

    /**
     *  @brief  新規ピアを作成します。
     *
     *  空きスロットを確保し、session_id/session_tv を生成してウィンドウを初期化します。\n
     *  送信元アドレスを dest_addr[path_idx] に記録し、n_paths を 1 に設定します。\n
     *  dest_addr[] のインデックスは ctx->sock[] / src_addr[] と直接対応します。\n
     *  path_last_recv_sec[path_idx] は後続の n1_update_path_recv() 呼び出しで設定される。\n
     *  max_peers 超過時はログ エラー後 NULL を返します (potr_internal_peer_table_is_full() で区別できます)。\n
     *  呼び出し元は peers_mutex を取得してから呼び出すこと。
     *
     *  @param[in,out]  ctx         セッション コンテキスト。
     *  @param[in]      sender_addr ピアの送信元アドレス (recvfrom で取得したアドレス)。
     *  @param[in]      path_idx    パケットを受信したサーバー ソケットのインデックス (ctx->sock[] のインデックス)。
     *  @return         成功時はピア コンテキストへのポインター、失敗時は NULL。
     *
     *  @attention      ピア数が上限未満なのに空きスロットがない場合は、ピア表の件数と使用状態が
     *                  食い違っているため、プロセスを異常終了させます。
     */
    extern potr_internal_peer_context *potr_internal_peer_create(potr_context *ctx,
                                                                 const cplat_ipv4_endpoint *sender_addr, int path_idx);

    /**
     *  @brief  ピアの特定パスをクリアしてスロットを未使用に戻す。
     *
     *  dest_addr[path_idx] をゼロ クリアし、path_last_recv_sec/nsec をリセット後 n_paths を減算します。\n
     *  タイムアウト・TCP FIN/RST などパス断の発生源によらず共通して呼び出す。\n
     *  呼び出し元は peers_mutex を取得してから呼び出すこと。
     *
     *  @param[in]      ctx         セッション コンテキスト。
     *  @param[in,out]  peer        対象ピア コンテキスト。
     *  @param[in]      path_idx    クリアするパスのインデックス (ctx->sock[] のインデックス)。
     */
    extern void potr_internal_peer_path_clear(const potr_context *ctx, potr_internal_peer_context *peer, int path_idx);

    /**
     *  @brief  ピア リソースを解放してスロットをクリアします。
     *
     *  ウィンドウ破棄・frag_buf 解放・send_window_mutex 解放・スロット クリアを行います。\n
     *  呼び出し元は peers_mutex を取得してから呼び出すこと。\n
     *  FIN の送信は呼び出し元が行うこと (本関数は送信しない)。
     *
     *  @param[in,out]  ctx     セッション コンテキスト。
     *  @param[in,out]  peer    解放するピア コンテキスト。
     */
    extern void potr_internal_peer_free(potr_context *ctx, potr_internal_peer_context *peer);

    /**
     *  @brief  GROUP の固定メンバー用ピアを開設時に作成します (受信状態は確保しません)。
     *  @param[in,out]  ctx    セッション コンテキスト。
     *  @param[in]      member 名簿の固定メンバー定義。
     *  @return         成功時はピア コンテキストへのポインター、失敗時は NULL。
     */
    extern potr_internal_peer_context *potr_internal_peer_create_group_fixed(potr_context *ctx,
                                                                             const potr_internal_group_member *member);

    /**
     *  @brief  GROUP の範囲の端局用ピアを認識時に作成します (受信状態は確保しません)。
     *  @param[in,out]  ctx         セッション コンテキスト。
     *  @param[in]      member_id   相手のメンバー ID。
     *  @param[in]      sender_addr 送信元エンドポイント。
     *  @param[in]      path_idx    受信経路番号。
     *  @param[out]     full_out    上限超過時に 1 を設定します (NULL 可)。
     *  @return         成功時はピア コンテキストへのポインター、失敗時は NULL。
     */
    extern potr_internal_peer_context *potr_internal_peer_create_group_range(potr_context *ctx, uint32_t member_id,
                                                                             const cplat_ipv4_endpoint *sender_addr,
                                                                             int path_idx, int *full_out);

    /**
     *  @brief  GROUP ピアの受信状態 (受信ウィンドウ、並べ替え、断片の結合) を確保し、初期状態に戻します。
     *
     *  受信ウィンドウの基点は決めず、次の有効な PING/DATA の通番で決める印 (POTR_INTERNAL_RECV_REBASE_ANY) を付けます。\n
     *  確保のきっかけになったパケットが、後の再送攻撃の検出で破棄されることがあるためです。\n
     *  確保済みの場合は、領域を使い回して初期状態に戻します。再送攻撃の検出の窓は変更しません。
     *
     *  @param[in,out]  ctx      セッション コンテキスト。
     *  @param[in,out]  peer     対象ピア。
     *  @return         成功時は POTR_OK、メモリ不足時は POTR_ERR_OUT_OF_MEMORY。
     */
    extern int potr_internal_peer_ensure_recv_state(potr_context *ctx, potr_internal_peer_context *peer);

    /**
     *  @brief  GROUP ピアの受信ウィンドウの基点を、合わせ直す印に従って決めます。
     *
     *  受信の検査をすべて通った PING/DATA について、受信ウィンドウへ渡す前に呼びます。\n
     *  合わせ直す必要がない場合は、何もしません。
     *
     *  @param[in,out]  peer     対象ピア。受信状態は確保済みであること。
     *  @param[in]      seq_num  受信した PING/DATA の通番。
     */
    extern void potr_internal_peer_rebase_recv_window(potr_internal_peer_context *peer, uint32_t seq_num);

    /**
     *  @brief  GROUP ピアの受信状態と監視の起点を解放します (ピア、peer_id、再送攻撃の検出の窓は維持)。
     *  @param[in,out]  peer 対象ピア。
     */
    extern void potr_internal_peer_release_recv_state(potr_internal_peer_context *peer);

    /**
     *  @brief  GROUP の固定メンバーをメンバー ID で検索します。
     *  @param[in]  ctx       セッション コンテキスト。
     *  @param[in]  member_id 固定メンバーの ID。
     *  @return     見つかった場合はピア コンテキストへのポインター、なければ NULL。
     */
    extern potr_internal_peer_context *potr_internal_peer_find_group_fixed(const potr_context *ctx, uint32_t member_id);

    /**
     *  @brief  GROUP のピアを (member_id, session_id, session_ts) で検索します。
     *  @param[in]  ctx        セッション コンテキスト。
     *  @param[in]  member_id  メンバー ID。
     *  @param[in]  session_id セッション識別子。
     *  @param[in]  session_ts セッション開始時刻。
     *  @return     見つかった場合はピア コンテキストへのポインター、なければ NULL。
     */
    extern potr_internal_peer_context *potr_internal_peer_find_group_by_session(const potr_context *ctx,
                                                                                uint32_t member_id, uint32_t session_id,
                                                                                const cplat_utc_time *session_ts);

    /**
     *  @brief  GROUP の未解放の範囲の端局を、メンバー ID と過去に学習した経路アドレスで検索します。
     *  @param[in]  ctx         セッション コンテキスト。
     *  @param[in]  member_id   メンバー ID。
     *  @param[in]  path_idx    受信経路番号。
     *  @param[in]  sender_addr 送信元エンドポイント。
     *  @return     見つかった場合はピア コンテキストへのポインター、なければ NULL。
     */
    extern potr_internal_peer_context *
    potr_internal_peer_find_group_range_by_learned_addr(const potr_context *ctx, uint32_t member_id, int path_idx,
                                                        const cplat_ipv4_endpoint *sender_addr);

    /**
     *  @brief  GROUP の解放済みセッション記録を検査します (peers_mutex 保持下で呼ぶ)。
     *  @param[in,out]  ctx           セッション コンテキスト。
     *  @param[in]      member_id     送信者メンバー ID。
     *  @param[in]      session_id    送信者セッション識別子。
     *  @param[in]      session_ts    送信者セッション開始時刻。
     *  @param[in]      full_counter  復元済み完全送出番号。NULL の場合は番号を比べません (暗号化なし、ハンドシェイク)。
     *  @param[in]      now           現在単調時刻。
     *  @param[out]     entry_out     範囲の端局の記録に一致して受理可の場合に、記録のコピーを返します (NULL 可)。
     *  @return         破棄すべきなら POTR_ERR_PROTOCOL、受理可なら POTR_OK。
     *
     *  FIN で切断した相手の同じセッションは、監視の期限の間は受理しません。期限の後と、期限切れで切断した相手は、
     *  @p full_counter が受け取った最大の番号より大きい場合だけ受理します。番号は時間では忘れません。\n
     *  暗号化が無効な構成では番号を認証できないため、呼び出し元は @p full_counter に NULL を渡し、番号を比べません。
     */
    extern int potr_internal_group_check_released_session(potr_context *ctx, uint32_t member_id, uint32_t session_id,
                                                          const cplat_utc_time *session_ts,
                                                          const potr_internal_u128 *full_counter,
                                                          cplat_monotonic_time now,
                                                          potr_internal_released_session_entry *entry_out);

    /**
     *  @brief  GROUP の範囲の端局の解放済みセッション記録を登録します (peers_mutex 保持下で呼ぶ)。
     *
     *  記録は時間では消えません。枠が足りない場合は、監視の期限の内にある FIN の記録以外を先に、古い順に捨てます。
     *
     *  @param[in,out]  ctx         セッション コンテキスト。
     *  @param[in]      kind        記録の種別。
     *  @param[in]      member_id   メンバー ID。
     *  @param[in]      session_id  セッション識別子。
     *  @param[in]      session_ts  セッション開始時刻。
     *  @param[in]      max_counter 認証済み最大の完全送出番号。
     *  @param[in]      now         現在単調時刻。
     */
    extern void potr_internal_group_record_released_session(potr_context *ctx, potr_internal_released_kind kind,
                                                            uint32_t member_id, uint32_t session_id,
                                                            const cplat_utc_time *session_ts,
                                                            potr_internal_u128 max_counter, cplat_monotonic_time now);

    /**
     *  @brief  GROUP の固定の相手を切断したことを記録します (peers_mutex 保持下で呼ぶ)。
     *
     *  相手のセッションと受け取った最大の番号を残し、その番号以下のパケットをすべて受信済みとして扱います。
     *
     *  @param[in,out]  ctx         セッション コンテキスト。
     *  @param[in,out]  peer        固定の相手ピア。
     *  @param[in]      kind        切断の種別。
     *  @param[in]      now         現在単調時刻。
     */
    extern void potr_internal_group_mark_fixed_released(potr_context *ctx, potr_internal_peer_context *peer,
                                                        potr_internal_released_kind kind, cplat_monotonic_time now);

    /**
     *  @brief  GROUP モードで、指定ピアの全経路へ FIN を送信します (ctx のセッションと tx_session を使用)。
     *  @param[in,out]  ctx  セッション コンテキスト。
     *  @param[in]      peer 対象ピア。
     */
    extern void potr_internal_group_send_fin_to_peer(potr_context *ctx, potr_internal_peer_context *peer);

    /**
     *  @brief          GROUP で、閉塞を知らせる FIN を、指定した経路で相手へ送信します (peers_mutex 保持下で呼ぶ)。
     *  @param[in,out]  ctx     セッション コンテキスト。
     *  @param[in]      peer    対象ピア。
     *  @param[in]      paths   送信する経路のビット。宛先が分からない経路と、開いていない経路は除きます。
     *
     *  閉塞の記録を加えた後に呼び出します。閉塞の判定を行わずに送ります。\n
     *  最後の DATA を待たせる指定 (POTR_FLAG_FIN_TARGET_VALID) は付けません。
     */
    extern void potr_internal_group_send_block_fin(potr_context *ctx, potr_internal_peer_context *peer, uint32_t paths);

    /**
     *  @brief          閉塞した範囲の端局のセッションとアドレスを記録し、ピアを解放します (peers_mutex 保持下で呼ぶ)。
     *  @param[in,out]  ctx     セッション コンテキスト。
     *  @param[in,out]  peer    範囲の端局のピア。解放後は参照できません。
     *  @param[in]      now     現在単調時刻。
     *
     *  切断の種別は POTR_INTERNAL_RELEASED_EXPIRED です。解除した後は、同じセッションの新しいパケットをすぐに受け入れます。
     */
    extern void potr_internal_group_release_blocked_peer(potr_context *ctx, potr_internal_peer_context *peer,
                                                         cplat_monotonic_time now);

    /**
     *  @brief          閉塞で解放したピアの識別子から、解放したときの記録を返します (peers_mutex 保持下で呼ぶ)。
     *  @param[in]      ctx     セッション コンテキスト。
     *  @param[in]      peer_id ピアの識別子。
     *  @return         記録へのポインター。閉塞で解放した記録がない場合は NULL。
     */
    extern const potr_internal_released_session_entry *potr_internal_group_find_blocked_release(const potr_context *ctx,
                                                                                                potr_peer_id peer_id);

    /**
     *  @brief  GROUP モードで、相手を切断した時刻から監視の期限が過ぎる時刻を返します。
     *  @param[in]  ctx セッション コンテキスト。
     *  @param[in]  now 現在単調時刻。
     *  @return     期限時刻 (health_timeout が有限でない場合は now)。
     */
    extern cplat_monotonic_time potr_internal_group_released_deadline(const potr_context *ctx,
                                                                      cplat_monotonic_time now);

    /**
     *  @brief  2 つのセッションの新旧を、開始時刻、識別子の順に比べます。
     *  @param[in]  a_id    比べるセッションの識別子。
     *  @param[in]  a_ts    比べるセッションの開始時刻。
     *  @param[in]  b_id    基準のセッションの識別子。
     *  @param[in]  b_ts    基準のセッションの開始時刻。
     *  @return     a が b より古ければ負、同じなら 0、新しければ正。
     */
    static inline int group_compare_session(uint32_t a_id, const cplat_utc_time *a_ts, uint32_t b_id,
                                            const cplat_utc_time *b_ts)
    {
        int ts_cmp = session_ts_compare(a_ts, b_ts);

        if (ts_cmp != 0)
        {
            return ts_cmp;
        }

        if (a_id < b_id)
        {
            return -1;
        }

        if (a_id > b_id)
        {
            return 1;
        }

        return 0;
    }

    /**
     *  @brief  GROUP の相手から届いたセッションを、既知のセッションと比べます (peers_mutex 保持下で呼ぶ)。
     *  @param[in]  peer        相手のピア。
     *  @param[in]  session_id  届いたセッションの識別子。
     *  @param[in]  session_ts  届いたセッションの開始時刻。
     *  @param[in]  now         現在単調時刻。
     *  @return     古いセッションとして破棄すべきなら負、既知のセッションと同じなら 0、新しいセッションなら正。
     *
     *  固定の相手の切断から監視の期限が過ぎた後は、開始時刻の新旧を比べず、別のセッションを新しいセッションとして扱います。
     *  時計が戻った直後に再起動した相手を受け入れるためです。
     */
    static inline int group_compare_peer_session(const potr_internal_peer_context *peer, uint32_t session_id,
                                                 const cplat_utc_time *session_ts, cplat_monotonic_time now)
    {
        int cmp;
        int order = 0;

        if (peer->peer_session_known == 0)
        {
            return 1;
        }

        cmp = group_compare_session(session_id, session_ts, peer->peer_session_id, &peer->peer_session_ts);

        if (cmp < 0 && peer->released_kind != POTR_INTERNAL_RELEASED_NONE &&
            cplat_monotonic_time_compare(&now, &peer->released_expire_at, &order) == CPLAT_OK && order >= 0)
        {
            return 1;
        }

        return cmp;
    }

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_PEER_TABLE_H */
