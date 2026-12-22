/**
 *******************************************************************************
 *  @file           config_member.h
 *  @brief          GROUP 名簿・CIDR 範囲・bind アドレス・自局メンバー ID 判定の内部 API を提供します。
 *******************************************************************************
 */

#ifndef POTR_PROTOCOL_CONFIG_MEMBER_H
#define POTR_PROTOCOL_CONFIG_MEMBER_H

#include <stddef.h>
#include <stdint.h>

#include <porter/porter_result.h>
#include <porter/porter_type.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /** IPv4 の固定アドレスまたは CIDR 範囲 (ホスト バイト オーダー) を表します。 */
    typedef struct potr_internal_ipv4_range
    {
        uint32_t network;    /**< ネットワーク アドレス (prefix 適用済み、ホスト バイト オーダー)。 */
        uint32_t mask;       /**< サブネット マスク (ホスト バイト オーダー)。 */
        uint8_t prefix_len;  /**< プレフィックス長 (0〜32)。固定アドレスは 32。 */
        uint8_t is_range;    /**< CIDR 指定なら 1、固定アドレス指定なら 0。 */
        uint8_t _pad[6];     /**< 8 [byte] アラインメント用の明示パディングです。 */
    } potr_internal_ipv4_range;

    /**
     *  @brief          IPv4 固定アドレスまたは CIDR 表記 ("a.b.c.d" または "a.b.c.d/n") を解析します。
     *  @param[in]      text      解析対象の文字列。NULL は不可。
     *  @param[out]     range_out 解析結果の格納先。NULL は不可。
     *  @retval         POTR_OK                   解析しました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT text または range_out が NULL です。
     *  @retval         POTR_ERR_INVALID_CONFIG   書式が不正です。
     */
    extern int potr_internal_ipv4_range_parse(const char *text, potr_internal_ipv4_range *range_out);

    /**
     *  @brief          ネットワーク バイト オーダーの IPv4 アドレスが範囲に含まれるか判定します。
     *  @param[in]      range     判定対象の範囲。NULL は不可。
     *  @param[in]      addr_nbo  IPv4 アドレス (ネットワーク バイト オーダー)。
     *  @return         含まれる場合は 1、含まれない場合は 0。
     */
    extern int potr_internal_ipv4_range_contains(const potr_internal_ipv4_range *range, uint32_t addr_nbo);

    /**
     *  @brief          メンバー定義が範囲メンバー (いずれかの経路に CIDR 指定を含む) か判定します。
     *  @param[in]      member メンバー定義。NULL は不可。
     *  @return         いずれかの経路が CIDR 指定なら 1、すべて固定アドレスなら 0。
     */
    extern int potr_internal_member_is_range(const potr_member_def *member);

    /**
     *  @brief          名簿から指定されたメンバー ID の要素を検索します。
     *  @param[in]      service   サービス定義。NULL は不可。
     *  @param[in]      member_id 検索するメンバー ID。
     *  @return         見つかった要素へのポインター、見つからない場合は NULL。
     */
    extern const potr_member_def *potr_internal_roster_find_member(const potr_service_def *service,
                                                                    uint32_t member_id);

    /**
     *  @brief          GROUP サービスの名簿を検証します。
     *  @param[in]      service              サービス定義。NULL は不可。
     *  @param[in]      self_member_id       自局のメンバー ID。0 は自局が分からないことを表します。
     *  @param[in]      require_fixed_member 固定メンバーが 1 つ以上必須なら非 0。
     *  @param[in]      effective_max_peers  上限検証に使う実効 max_peers (0 の場合は POTR_DEFAULT_MAX_PEERS)。
     *  @retval         POTR_OK                   名簿は有効です。
     *  @retval         POTR_ERR_INVALID_ARGUMENT service が NULL です。
     *  @retval         POTR_ERR_INVALID_CONFIG   名簿の項目・重複・固定メンバー有無・上限に誤りがあります。
     *
     *  同じ経路上で 2 メンバーのアドレスや範囲が重なってもエラーにはしません。\n
     *  上限の検査では、自局を除いた固定のメンバーの数を effective_max_peers と比べます。
     *  自局が分からない場合は、範囲のメンバーがあれば固定のメンバーの数、なければ固定のメンバーの数 - 1 と比べます。
     */
    extern int potr_internal_roster_validate(const potr_service_def *service, uint32_t self_member_id,
                                             int require_fixed_member, uint32_t effective_max_peers);

    /**
     *  @brief          自局のインターフェイス アドレスを列挙し、名簿と照合して自局のメンバー ID を判定します。
     *  @param[in]      service       サービス定義。NULL は不可。
     *  @param[out]     member_id_out 判定結果の格納先。NULL は不可。
     *  @retval         POTR_OK                   ちょうど 1 メンバーに一致しました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT service または member_id_out が NULL です。
     *  @retval         POTR_ERR_INVALID_CONFIG   名簿が不正、または 2 メンバー以上に一致しました。
     *  @retval         POTR_ERR_NOT_FOUND        一致するメンバーがありません。
     *  @retval         POTR_ERR_OUT_OF_MEMORY    一時領域を確保できません。
     *  @retval         POTR_ERR_IO               自局アドレスの列挙に失敗しました。
     */
    extern int potr_internal_member_id_resolve(const potr_service_def *service, uint32_t *member_id_out);

    /**
     *  @brief          役割・メンバー ID・コールバックの組み合わせを検証します。
     *  @param[in]      type      通信種別。
     *  @param[in]      role      役割。
     *  @param[in]      member_id メンバー ID。
     *  @param[in]      callback  受信コールバック。
     *  @retval         POTR_OK                   整合しています。
     *  @retval         POTR_ERR_INVALID_ARGUMENT 組み合わせが不正です。
     */
    extern int potr_internal_validate_role_member_callback(potr_type type, potr_role role, uint32_t member_id,
                                                           potr_recv_fn callback);

    /**
     *  @brief          open 関数へ渡された bind アドレス配列を検証します。
     *  @param[in]      service         サービス定義。NULL は不可。
     *  @param[in]      member_id       自局のメンバー ID。
     *  @param[in]      bind_addrs      経路ごとの bind アドレス配列。NULL 可。
     *  @param[in]      bind_addr_count bind_addrs の要素数。
     *  @retval         POTR_OK                   有効です。
     *  @retval         POTR_ERR_INVALID_ARGUMENT 引数が不正、非 GROUP で非 NULL、または名簿の範囲外です。
     *  @retval         POTR_ERR_INVALID_CONFIG   名簿に member_id が存在しません。
     */
    extern int potr_internal_bind_addrs_validate(const potr_service_def *service, uint32_t member_id,
                                                 const char *const *bind_addrs, size_t bind_addr_count);

    /**
     *  @brief          サービス定義から、同じ元の秘密を持ちうる局の最大数を算出します。
     *  @param[in]      service             サービス定義。NULL は不可。
     *  @param[in]      effective_max_peers 実効 max_peers (0 の場合は POTR_DEFAULT_MAX_PEERS)。
     *  @param[out]     stations_out        局数の格納先 (上限超過時は POTR_AUTH_FAIL_MAX_STATIONS + 1 に飽和)。
     *  @return         成功時は POTR_OK、引数不正時は POTR_ERR_INVALID_ARGUMENT、名簿書式不正時は POTR_ERR_INVALID_CONFIG。
     */
    extern int potr_internal_auth_failure_service_stations(const potr_service_def *service,
                                                           uint32_t effective_max_peers, uint64_t *stations_out);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_PROTOCOL_CONFIG_MEMBER_H */
