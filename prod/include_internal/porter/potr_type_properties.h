/**
 *******************************************************************************
 *  @file           potr_type_properties.h
 *  @brief          フロー制御やコマンドからもコンテキストの定義なしで使える通信種別の判定を提供します。
 *******************************************************************************
 */
#ifndef POTR_TYPE_PROPERTIES_H
#define POTR_TYPE_PROPERTIES_H

#include <porter/porter_type.h>

/** RAW 系通信種別 (POTR_TYPE_*_RAW / POTR_TYPE_UNICAST_RAW_GROUP) か判定します。失敗モードのない述語のため共通結果コードの適用対象外。 */
static inline int is_raw_type(potr_type t)
{
    return t == POTR_TYPE_UNICAST_RAW || t == POTR_TYPE_MULTICAST_RAW || t == POTR_TYPE_BROADCAST_RAW ||
           t == POTR_TYPE_UNICAST_RAW_GROUP;
}

/** TCP 通信種別 (POTR_TYPE_TCP / POTR_TYPE_TCP_BIDIR) か判定します。失敗モードのない述語のため共通結果コードの適用対象外。 */
static inline int is_tcp_type(potr_type t)
{
    return t == POTR_TYPE_TCP || t == POTR_TYPE_TCP_BIDIR;
}

/** 再送を行う UDP の通信種別 (UDP のうち RAW 系を除く 5 種別) か判定します。失敗モードのない述語のため共通結果コードの適用対象外。 */
static inline int is_reliable_udp_type(potr_type t)
{
    return !is_raw_type(t) && !is_tcp_type(t);
}

/** 双方向 UDP (1 対 1 または N 対 1) の通信種別か判定します。 */
static inline int is_bidirectional_udp_type(potr_type t)
{
    return (t == POTR_TYPE_UNICAST_BIDIR) || (t == POTR_TYPE_UNICAST_BIDIR_N1);
}

/** 再送を行う UDP で複数の受信者に共通の宛先を使うか判定します。 */
static inline int type_uses_shared_destination(potr_type t)
{
    return (t == POTR_TYPE_MULTICAST) || (t == POTR_TYPE_BROADCAST);
}

/** 送信者にも受信コールバックが必要な 1 対 1 の双方向通信種別か判定します。 */
static inline int is_bidirectional_pair_type(potr_type t)
{
    return (t == POTR_TYPE_UNICAST_BIDIR) || (t == POTR_TYPE_TCP_BIDIR);
}

/** GROUP 通信種別か判定します。 */
static inline int is_group_type(potr_type t)
{
    return t == POTR_TYPE_UNICAST_RAW_GROUP;
}

/** 固定メンバーが 1 つ以上必須な GROUP 通信種別 (UDP ユニキャストと TCP の GROUP) か判定します。 */
static inline int is_group_requiring_fixed_member(potr_type t)
{
    return t == POTR_TYPE_UNICAST_RAW_GROUP;
}

#endif /* POTR_TYPE_PROPERTIES_H */
