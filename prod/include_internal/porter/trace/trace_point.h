/**
 *******************************************************************************
 *  @file           trace_point.h
 *  @brief          送受信の記録点が、観測したパケットを通信記録へ渡すための関数を提供します。
 *
 *  送信の記録点は、ソケットへの送出の結果が確定した直後に potr_internal_trace_point_send() を呼びます。\n
 *  受信の記録点は、受信検証の結果が確定した時点 (破棄する直前、または種別ごとの処理へ渡す直前) に
 *  potr_internal_trace_point_recv() を呼びます。\n
 *  経路ごとの UDP データグラムまたは TCP の porter フレーム 1 個につき、1 回だけ呼びます。
 *
 *  専用ファイルのパスがないサービス (recorder がない) では、関数を呼び出さずに戻ります。
 *  記録していない間は、ロックの取得も時刻の取得もしません。
 *
 *******************************************************************************
 */

#ifndef POTR_TRACE_TRACE_POINT_H
#define POTR_TRACE_TRACE_POINT_H

#include <stddef.h>
#include <stdint.h>

#include <cplat/net/endpoint.h>
#include <cplat/sync/atomic.h>
#include <porter/porter_result.h>
#include <porter/porter_type.h>
#include <porter/potr_context.h>
#include <porter/trace/trace_record.h>

/** 相手のエンドポイントを 1 個の値へ詰めるときに、アドレスを置くビット位置。 */
#define POTR_TRACE_POINT_ENDPOINT_ADDRESS_SHIFT 16U

/** 相手のエンドポイントを 1 個の値へ詰めたときの、ポートの範囲。 */
#define POTR_TRACE_POINT_ENDPOINT_PORT_MASK 0xFFFFULL

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
     *  @brief          受信した入力を破棄した理由です。記録の結果の項目に格納します。
     *
     *  受信検証 (解析、サービス ID、送信元、認証と開封、リプレイ、セッションの採否、相手の受け入れ) の結果を表します。\n
     *  受信検証を通過した後の処理 (受信ウィンドウでの重複の除去など) は、対象にしません。
     */
    typedef enum potr_internal_trace_discard_reason
    {
        /**
         *  解析できない、または自分の役割では受け取らない形式である
         *  (ヘッダーの長さの不足、ペイロード長の不整合、形式が不正なフロー制御パケット、受信報告、HANDSHAKE、
         *  自分の役割や通信種別では受け取らない種別のパケット、受け取らない状態のフロー制御パケット)。
         *  受け取らない種別の例は、UDP の片方向の送信者が受けた DATA と PING、KEY を使わない側が受けた KEY である。
         */
        POTR_TRACE_DISCARD_MALFORMED = POTR_TRACE_RESULT_RECV_DISCARD_BASE,

        /** サービス ID が自分のサービスと異なる。 */
        POTR_TRACE_DISCARD_SERVICE_MISMATCH = POTR_TRACE_RESULT_RECV_DISCARD_BASE + 1,

        /** 送信元のアドレスまたはポートが、受け入れる条件に合わない。または、HANDSHAKE の相手が、鍵を確立している相手と違う。 */
        POTR_TRACE_DISCARD_SOURCE_MISMATCH = POTR_TRACE_RESULT_RECV_DISCARD_BASE + 2,

        /**
         *  認証または開封に失敗した
         *  (鍵の未確立、暗号化の有無の不整合、認証の方式が違うサービスに届いた HANDSHAKE、
         *  TCP の接続を確立した後に届いた HANDSHAKE、鍵の導出と HANDSHAKE の認証の処理の途中でのメモリの不足を含む)。
         */
        POTR_TRACE_DISCARD_AUTHENTICATION = POTR_TRACE_RESULT_RECV_DISCARD_BASE + 3,

        /** リプレイの検査で破棄した (重複、窓の外、古いセッション)。 */
        POTR_TRACE_DISCARD_REPLAY = POTR_TRACE_RESULT_RECV_DISCARD_BASE + 4,

        /** 採用していないセッションからの入力である (未登録の相手、古いセッションを含む)。 */
        POTR_TRACE_DISCARD_SESSION = POTR_TRACE_RESULT_RECV_DISCARD_BASE + 5,

        /** 受け入れを拒否している相手からの入力である。 */
        POTR_TRACE_DISCARD_REFUSED = POTR_TRACE_RESULT_RECV_DISCARD_BASE + 6,

        /** 新しい相手を受け入れると、同時に区別する相手の数の上限 (max_peers) を超える。 */
        POTR_TRACE_DISCARD_PEER_LIMIT = POTR_TRACE_RESULT_RECV_DISCARD_BASE + 7,

        /**
         *  資源を確保できない (メモリの不足、相手の受信状態の確保の失敗、時計の読み取りの失敗、
         *  TCP の接続の登録とスレッドの開始の失敗など)。
         *  鍵の導出と HANDSHAKE の認証の処理の途中でのメモリの不足は、POTR_TRACE_DISCARD_AUTHENTICATION とする。
         */
        POTR_TRACE_DISCARD_RESOURCE = POTR_TRACE_RESULT_RECV_DISCARD_BASE + 8,

        /** 受け取れる大きさを超えている (両端の max_payload の違い)。 */
        POTR_TRACE_DISCARD_TOO_LARGE = POTR_TRACE_RESULT_RECV_DISCARD_BASE + 9,

        /** 送信元または受信した経路との通信を閉塞している。 */
        POTR_TRACE_DISCARD_BLOCKED = POTR_TRACE_RESULT_RECV_DISCARD_BASE + 10
    } potr_internal_trace_discard_reason;

    /**
     *  @brief          送出したパケット 1 件を通信記録へ渡します。
     *  @param[in,out]  ctx           セッション コンテキスト。NULL は不可です。
     *  @param[in]      path_idx      送出した経路の番号。
     *  @param[in]      plain_packet  封緘の前のパケット (ネットワーク バイト オーダー)。
     *                                平文の本文を渡せない場合は NULL。
     *  @param[in]      wire          封緘した通信時の表現の先頭。NULL は不可です。
     *  @param[in]      wire_size     通信時の表現の長さ [byte]。
     *  @param[in]      endpoint      送出先。TCP では NULL を渡し、接続の相手を使います。
     *  @param[in]      send_result   送出の結果。POTR_OK 以外は失敗として記録します。
     *  @param[in]      retransmit    送信側で再送と判定した DATA の場合は 1、それ以外は 0。
     *
     *  記録の識別情報 (パケット種別、セッション、両通番) は、通信時の表現から読み取ります。\n
     *  平文で記録する指定がある場合は、@p plain_packet の本文 (封緘の前の表現) を渡します。
     *  HANDSHAKE は、指定によらず通信時の表現を渡します。\n
     *  再送の印は、DATA にだけ付けます。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。@p wire と @p plain_packet は、呼び出しの間だけ参照します。
     *
     *  @note           呼び出しには potr_internal_trace_point_send() を使います。
     */
    extern void potr_internal_trace_point_record_send(potr_context *ctx, int path_idx, const potr_packet *plain_packet,
                                                      const uint8_t *wire, size_t wire_size,
                                                      const cplat_ipv4_endpoint *endpoint, int send_result,
                                                      int retransmit);

    /**
     *  @brief          受信した入力 1 件を、受信検証の結果とともに通信記録へ渡します。
     *  @param[in,out]  ctx       セッション コンテキスト。NULL は不可です。
     *  @param[in]      path_idx  受信した経路の番号。
     *  @param[in]      wire      受信した通信時の表現の先頭。NULL は不可です。
     *  @param[in]      wire_size 受信した長さ [byte]。
     *  @param[in]      packet    解析済みのパケット (ホスト バイト オーダー)。解析できなかった場合は NULL。
     *  @param[in]      endpoint  送信元。TCP では NULL を渡し、接続の相手を使います。
     *  @param[in]      result    POTR_TRACE_RESULT_OK、または @ref potr_internal_trace_discard_reason の値。
     *
     *  @p packet が NULL の場合は、読み取れない項目 (パケット種別、セッション、両通番) を有効にしません。\n
     *  本文は、@p result が POTR_TRACE_RESULT_OK の場合だけ渡します。
     *  平文で記録する指定がある場合は、開封と検証に成功した後の @p packet の本文を渡します。
     *  HANDSHAKE は、指定によらず通信時の表現を渡します。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。@p wire と @p packet は、呼び出しの間だけ参照します。
     *
     *  @note           呼び出しには potr_internal_trace_point_recv() を使います。
     */
    extern void potr_internal_trace_point_record_recv(potr_context *ctx, int path_idx, const uint8_t *wire,
                                                      size_t wire_size, const potr_packet *packet,
                                                      const cplat_ipv4_endpoint *endpoint, int result);

#ifdef __cplusplus
}
#endif /* __cplusplus */

/**
 *  @brief          通信記録を利用するサービスに限り、送出したパケット 1 件を通信記録へ渡します。
 *
 *  引数は potr_internal_trace_point_record_send() と同じです。\n
 *  recorder がないサービスでは、関数を呼び出さずに戻ります (通信記録を使わない場合の通信の速さを保ちます)。\n
 *  閉塞により OS へ渡さなかったパケット (POTR_ERR_BLOCKED) は、送出していないため記録しません。
 *
 *  @param[in,out]  ctx           セッション コンテキスト。
 *  @param[in]      path_idx      送出した経路の番号。
 *  @param[in]      plain_packet  封緘の前のパケット。
 *  @param[in]      wire          通信時の表現の先頭。
 *  @param[in]      wire_size     通信時の表現の長さ [byte]。
 *  @param[in]      endpoint      送出先。TCP では NULL。
 *  @param[in]      send_result   送出の結果。
 *  @param[in]      retransmit    送信側で再送と判定した DATA の場合は 1。
 */
static inline void potr_internal_trace_point_send(potr_context *ctx, int path_idx, const potr_packet *plain_packet,
                                                  const uint8_t *wire, size_t wire_size,
                                                  const cplat_ipv4_endpoint *endpoint, int send_result, int retransmit)
{
    if (ctx->trace_recorder != NULL && send_result != POTR_ERR_BLOCKED)
    {
        potr_internal_trace_point_record_send(ctx, path_idx, plain_packet, wire, wire_size, endpoint, send_result,
                                              retransmit);
    }
}

/**
 *  @brief          通信記録を利用するサービスに限り、受信した入力 1 件を通信記録へ渡します。
 *
 *  引数は potr_internal_trace_point_record_recv() と同じです。\n
 *  recorder がないサービスでは、関数を呼び出さずに戻ります。
 *
 *  @param[in,out]  ctx       セッション コンテキスト。
 *  @param[in]      path_idx  受信した経路の番号。
 *  @param[in]      wire      受信した通信時の表現の先頭。
 *  @param[in]      wire_size 受信した長さ [byte]。
 *  @param[in]      packet    解析済みのパケット。解析できなかった場合は NULL。
 *  @param[in]      endpoint  送信元。TCP では NULL。
 *  @param[in]      result    POTR_TRACE_RESULT_OK、または破棄した理由。
 */
static inline void potr_internal_trace_point_recv(potr_context *ctx, int path_idx, const uint8_t *wire,
                                                  size_t wire_size, const potr_packet *packet,
                                                  const cplat_ipv4_endpoint *endpoint, int result)
{
    if (ctx->trace_recorder != NULL)
    {
        potr_internal_trace_point_record_recv(ctx, path_idx, wire, wire_size, packet, endpoint, result);
    }
}

/**
 *  @brief          TCP の経路の接続の相手を、記録点が読める形で保持します。
 *
 *  接続管理スレッドが、接続を確立した時点 (送受信とヘルス チェックのスレッドを起動する前) に呼びます。
 *  記録点は、ロックを取得せずに読み取ります。
 *
 *  @param[in,out]  ctx       セッション コンテキスト。
 *  @param[in]      path_idx  経路の番号。
 *  @param[in]      endpoint  接続の相手 (ネットワーク バイト オーダー)。
 */
static inline void potr_internal_trace_point_set_tcp_peer(potr_context *ctx, int path_idx,
                                                          const cplat_ipv4_endpoint *endpoint)
{
    uint64_t packed =
        ((uint64_t)endpoint->address << POTR_TRACE_POINT_ENDPOINT_ADDRESS_SHIFT) | (uint64_t)endpoint->port;

    cplat_atomic_store_u64(&ctx->trace_tcp_peer[path_idx], packed, CPLAT_MEMORY_ORDER_RELEASE);
}

#endif /* POTR_TRACE_TRACE_POINT_H */
