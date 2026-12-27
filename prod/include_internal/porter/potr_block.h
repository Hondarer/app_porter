/**
 *******************************************************************************
 *  @file           potr_block.h
 *  @brief          閉塞の記録と照合の内部ヘッダーです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/26
 *  @version        1.0.0
 *
 *  閉塞の記録を追加、解除、照合します。記録に合わせて接続や送信待ちのデータを後始末する処理は、
 *  porter/thread/potr_block_apply.h が扱います。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef POTR_BLOCK_H
#define POTR_BLOCK_H

#include <stddef.h>
#include <stdint.h>

#include <porter/porter_type.h>
#include <porter/potr_context.h>

/** すべての経路を対象とする記録の経路番号です。 */
#define POTR_INTERNAL_BLOCK_ALL_PATHS (-1)

/** すべての経路のビットです。 */
#define POTR_INTERNAL_BLOCK_PATH_MASK ((1U << POTR_MAX_PATH) - 1U)

/** potr_internal_block_table::pending_paths で、全経路の閉塞による切断を表すビットです。 */
#define POTR_INTERNAL_BLOCK_PENDING_SERVICE (1U << POTR_MAX_PATH)

/** potr_internal_block_table::pending_paths のすべてのビットです。 */
#define POTR_INTERNAL_BLOCK_PENDING_ALL (POTR_INTERNAL_BLOCK_PATH_MASK | POTR_INTERNAL_BLOCK_PENDING_SERVICE)

/** 引数の検査を終えた、閉塞、解除、または接続の対象です。 */
typedef struct potr_internal_block_target
{
    const potr_internal_group_member *member; /**< 相手の名簿の要素。すべての相手の場合は NULL。 */
    const char *address_text;                 /**< 指定された端局のアドレスの文字列。指定がない場合は NULL。 */
    uint32_t address;                         /**< 指定された端局のアドレス (NBO)。指定がない場合は 0。 */
    int path_index;                           /**< 経路番号。すべての経路の場合は POTR_INTERNAL_BLOCK_ALL_PATHS。 */
} potr_internal_block_target;

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
     *  @brief          閉塞の記録の同期資源を生成します。
     *  @param[in,out]  ctx     セッション コンテキスト。
     *  @retval         POTR_OK             生成しました。
     *  @retval         POTR_ERR_UNKNOWN    同期資源を生成できません。
     *
     *  失敗した場合も、生成済みの資源は potr_internal_block_dispose() で破棄します。
     */
    extern int potr_internal_block_init(potr_context *ctx);

    /**
     *  @brief          閉塞の記録と同期資源を破棄します。
     *  @param[in,out]  ctx     セッション コンテキスト。参照する全スレッドの終了後に呼び出します。
     */
    extern void potr_internal_block_dispose(potr_context *ctx);

    /**
     *  @brief          閉塞と解除の引数を検査し、対象を求めます。
     *  @param[in]      ctx         セッション コンテキスト。
     *  @param[in]      peer        相手。すべての相手の場合は NULL。
     *  @param[in]      path_index  経路番号。すべての経路の場合は POTR_BLOCK_ALL_PATHS。
     *  @param[out]     target_out  対象の格納先。address_text は peer の文字列を指します。
     *  @retval         POTR_OK                    対象を求めました。
     *  @retval         POTR_ERR_UNSUPPORTED       種別が対応していない単位です。
     *  @retval         POTR_ERR_NOT_FOUND         名簿にないメンバー ID、または自局です。
     *  @retval         POTR_ERR_INVALID_ARGUMENT  経路番号またはアドレスに誤りがあります。
     */
    extern int potr_internal_block_resolve(const potr_context *ctx, const potr_block_peer *peer, size_t path_index,
                                           potr_internal_block_target *target_out);

    /**
     *  @brief          閉塞を記録します。
     *  @param[in,out]  ctx     セッション コンテキスト。
     *  @param[in]      target  検査済みの対象。
     *  @retval         POTR_OK                 記録しました。同じ単位の記録がある場合も含みます。
     *  @retval         POTR_ERR_OUT_OF_MEMORY  記録を確保できません。
     *  @pre            GROUP では、呼び出し元が peers_mutex を保持します。
     *
     *  対象の端局が接続中の場合は、その端局のすべての経路のアドレスを記録に加えます。
     */
    extern int potr_internal_block_add(potr_context *ctx, const potr_internal_block_target *target);

    /**
     *  @brief          閉塞の記録を消します。
     *  @param[in,out]  ctx     セッション コンテキスト。
     *  @param[in]      target  検査済みの対象。
     *  @retval         POTR_OK             記録を消しました。
     *  @retval         POTR_ERR_NOT_FOUND  同じ単位の記録がありません。
     *  @pre            GROUP では、呼び出し元が peers_mutex を保持します。
     */
    extern int potr_internal_block_remove(potr_context *ctx, const potr_internal_block_target *target);

    /**
     *  @brief          閉塞の記録を、閉塞した順に取り出します。
     *  @param[in,out]  ctx       セッション コンテキスト。
     *  @param[out]     items     格納先。capacity が 0 の場合は NULL を指定できます。
     *  @param[in]      capacity  items の要素数。
     *  @return         全件数。
     */
    extern size_t potr_internal_block_list(potr_context *ctx, potr_block_info *items, size_t capacity);

    /**
     *  @brief          すべての相手を対象に閉塞している経路を返します。
     *  @param[in]      ctx     セッション コンテキスト。
     *  @return         閉塞している経路のビット。サービス全体の閉塞では、すべての経路のビット。
     *  @par            スレッド セーフ
     *                  ロックを取得せずに呼び出せます。
     */
    extern uint32_t potr_internal_block_service_paths(const potr_context *ctx);

    /**
     *  @brief          すべての相手との通信を、自局の全経路で閉塞しているかを判定します。
     *  @param[in]      ctx     セッション コンテキスト。
     *  @return         閉塞していれば 1、それ以外は 0。経路を 1 本ずつ閉塞した場合も含みます。
     *  @par            スレッド セーフ
     *                  ロックを取得せずに呼び出せます。
     */
    extern int potr_internal_block_is_service_blocked(const potr_context *ctx);

    /**
     *  @brief          閉塞を反映する経路の印を加えます。
     *  @param[in,out]  ctx     セッション コンテキスト。
     *  @param[in]      paths   加えるビット (potr_internal_block_table::pending_paths)。
     *  @par            スレッド セーフ
     *                  ロックを取得せずに呼び出せます。
     */
    extern void potr_internal_block_add_pending(potr_context *ctx, uint32_t paths);

    /**
     *  @brief          閉塞を反映する経路の印を取り出します。
     *  @param[in,out]  ctx     セッション コンテキスト。
     *  @param[in]      paths   取り出すビット。
     *  @return         取り出したビット。指定したビットのうち、印のないビットは 0 です。
     *  @par            スレッド セーフ
     *                  ロックを取得せずに呼び出せます。
     */
    extern uint32_t potr_internal_block_take_pending(potr_context *ctx, uint32_t paths);

    /**
     *  @brief          GROUP のピアとの通信を閉塞している経路を求めます。
     *  @param[in,out]  ctx     セッション コンテキスト。
     *  @param[in]      peer    対象のピア。
     *  @return         閉塞している経路のビット。
     *  @pre            呼び出し元が peers_mutex を保持します。
     */
    extern uint32_t potr_internal_block_peer_paths(potr_context *ctx, const potr_internal_peer_context *peer);

    /**
     *  @brief          GROUP のピアの全経路を閉塞しているかを、ピアに反映済みの状態から判定します。
     *  @param[in]      ctx     セッション コンテキスト。
     *  @param[in]      peer    対象のピア。
     *  @return         宛先が分かっていて自局にもある経路を、すべて閉塞していれば 1、それ以外は 0。
     *  @pre            呼び出し元が peers_mutex を保持します。
     */
    extern int potr_internal_block_is_peer_blocked(const potr_context *ctx, const potr_internal_peer_context *peer);

    /**
     *  @brief          GROUP の対象 (メンバー、または範囲の 1 局) との通信を閉塞している経路を求めます。
     *  @param[in,out]  ctx        セッション コンテキスト。
     *  @param[in]      member_id  メンバー ID。
     *  @param[in]      address    範囲の端局のアドレス (NBO)。固定の相手では 0。
     *  @return         閉塞している経路のビット。
     */
    extern uint32_t potr_internal_block_station_paths(potr_context *ctx, uint32_t member_id, uint32_t address);

    /**
     *  @brief          GROUP で受信したパケットを、認証の前に閉塞により破棄するかを判定します。
     *  @param[in,out]  ctx         セッション コンテキスト。
     *  @param[in]      packet      受信したパケット (ホスト バイト オーダー)。
     *  @param[in]      path_idx    受信した経路の番号。
     *  @param[in]      address     送信元アドレス (NBO)。
     *  @param[in]      has_peer    送信者のセッションを認識済みのピアがあるか。鍵の確立のパケットでは 0 とします。
     *  @return         破棄するなら 1、認証へ進めるなら 0。
     *
     *  次のパケットは、閉塞の記録に加える情報を持つため、認証へ進めます。
     *  認証に合格した後に potr_internal_block_learn() を呼び出し、閉塞を判定し直してください。
     *
     *  - 記録にあるアドレスから届き、記録にないセッションを使う、認識済みのピアのパケット。
     *  - 記録にあるセッションを使い、記録にないアドレスから届いたパケット。証明書方式では、認識済みのピアがある場合に限ります。
     */
    extern int potr_internal_block_rejects_packet(potr_context *ctx, const potr_packet *packet, int path_idx,
                                                  uint32_t address, int has_peer);

    /**
     *  @brief          認証に合格したパケットから、閉塞の記録にある端局のアドレスとセッションを加えます。
     *  @param[in,out]  ctx         セッション コンテキスト。
     *  @param[in]      peer        同じセッションの認識済みのピア。ない場合は NULL。
     *  @param[in]      member_id   送信者のメンバー ID。
     *  @param[in]      path_idx    受信した経路の番号。
     *  @param[in]      address     送信元アドレス (NBO)。
     *  @param[in]      session_id  送信者のセッション識別子。
     *  @param[in]      session_ts  送信者のセッション開始時刻。
     *  @pre            呼び出し元が peers_mutex を保持します。
     *
     *  記録のアドレスまたはセッションが一致する場合に、送信元と、ピアが持つ全経路のアドレスを記録に加えます。\n
     *  同じ単位の 2 つの記録が同じ端局と分かった場合は、先に閉塞した記録へまとめます。
     */
    extern void potr_internal_block_learn(potr_context *ctx, const potr_internal_peer_context *peer, uint32_t member_id,
                                          int path_idx, uint32_t address, uint32_t session_id,
                                          const cplat_utc_time *session_ts);

    /**
     *  @brief          UDP の宛先への送出を閉塞しているかを判定します。
     *  @param[in,out]  ctx       セッション コンテキスト。
     *  @param[in]      path_idx  経路番号。
     *  @param[in]      endpoint  宛先。
     *  @return         閉塞していれば 1、それ以外は 0。
     *  @par            スレッド セーフ
     *                  udp_send_mutex を保持したまま呼び出せます。
     */
    extern int potr_internal_block_is_destination_blocked(potr_context *ctx, int path_idx,
                                                          const cplat_ipv4_endpoint *endpoint);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_BLOCK_H */
