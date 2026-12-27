/**
 *******************************************************************************
 *  @file           config_check.h
 *  @brief          設定構造体の検証 (段階 4) と共通の実効値計算関数を提供します。
 *******************************************************************************
 */

#ifndef POTR_PROTOCOL_CONFIG_CHECK_H
#define POTR_PROTOCOL_CONFIG_CHECK_H

#include <stdint.h>

#include <porter/porter_type.h>
#include <porter/protocol/config_report.h>
#include <porter/protocol/config_schema.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /** 段階 3 で誤りが見つかった項目を記録し、段階 4 の前提崩れ制約を省くためのビット集合です。 */
    typedef struct potr_internal_config_field_errors
    {
        uint64_t service_mask;          /**< service 固定キー (SFIELD_*) の誤りビット。 */
        uint32_t global_mask;           /**< global 既知キー (GFIELD_*) の誤りビット。 */
        uint8_t src_addr_mask;          /**< src_addr1..8 (bit 0..7) の誤りビット。 */
        uint8_t dst_addr_mask;          /**< dst_addr1..8 (bit 0..7) の誤りビット。 */
        uint8_t path_group_mask;        /**< path_group1..8 (bit 0..7) の誤りビット。 */
        uint8_t has_path_group_bitmask; /**< JSONC に明示指定された path_group1..8 (bit 0..7)。 */
    } potr_internal_config_field_errors;

    /**
     *  @brief          設定値のマルチキャスト送信 TTL をソケット用の実効値へ変換します。
     *  @param[in]      configured_ttl 設定値。0 は構造体での未指定 (既定値 POTR_DEFAULT_TTL) を表します。
     *  @return         実効 TTL (1..255)。
     *
     *  設定の検証および通信側のマルチキャスト ソケット初期化の双方がこの関数を使用します。\n
     *  入力 0 は POTR_DEFAULT_TTL (1) へ変換し、1 から 255 はそのまま返します。
     */
    extern unsigned int potr_internal_config_effective_ttl(uint8_t configured_ttl);

    /**
     *  @brief          欠番を待つ時間を、通信種別に合わせて解決します。
     *  @param[in]      type            通信種別。
     *  @param[in]      reorder_timeout 全体設定の reorder_timeout。INHERIT は種別ごとの既定値を使います。
     *  @return         欠番を待つ時間。0 は待たないことを表します。
     *
     *  既定値は、再送しない RAW の通信種別が POTR_DEFAULT_RAW_REORDER_TIMEOUT_MS、それ以外が 0 です。\n
     *  再送する通信種別は、追い越されてもデータを失わず、待たないほうが早く再送を求められるためです。\n
     *  値を指定した場合は、どの通信種別でもその値を返します。
     */
    extern cplat_timespan potr_internal_config_resolve_reorder_wait(potr_type type,
                                                                    const potr_time_setting *reorder_timeout);

    /**
     *  @brief          通信種別とサービス単位の上書きを考慮した実効ヘルス チェック間隔とタイムアウトを求めます。
     *  @param[in]      service         サービス定義。NULL は不可。
     *  @param[in]      global          グローバル設定。NULL は不可。
     *  @param[out]     interval_out 実効ヘルス チェック間隔と制御状態。NULL 可。
     *  @param[out]     timeout_out  実効ヘルス チェック タイムアウトと制御状態。NULL 可。
     */
    extern void potr_internal_config_resolve_health(const potr_service_def *service, const potr_global_config *global,
                                                    potr_time_setting *interval_out, potr_time_setting *timeout_out);

    /**
     *  @brief          サービス単位の上書きを考慮した、グループ鍵を替える周期の実効値を求めます。
     *  @param[in]      service サービス定義。NULL は不可。
     *  @param[in]      global  グローバル設定。NULL は不可。
     *  @return         周期と制御状態。周期の処理を行わない場合、control は POTR_TIME_CONTROL_DISABLED です。
     */
    extern potr_time_setting potr_internal_config_resolve_group_key_renew_interval(const potr_service_def *service,
                                                                                   const potr_global_config *global);

    /** 送信の速さの制限の 2 項目を、global とサービスの値を合わせて判定した結果です。 */
    typedef enum potr_internal_send_rate_state
    {
        POTR_INTERNAL_SEND_RATE_STATE_NONE = 0,          /**< 制限しない。RAW の通信種別を含みます。 */
        POTR_INTERNAL_SEND_RATE_STATE_ENABLED = 1,       /**< 制限する。 */
        POTR_INTERNAL_SEND_RATE_STATE_UNDETERMINED = 2,  /**< 使う値に誤りがあるため、判定できない。 */
        POTR_INTERNAL_SEND_RATE_STATE_BURST_MISSING = 3, /**< 速度を制限するのに、集中許容量の指定がない。 */
        POTR_INTERNAL_SEND_RATE_STATE_BURST_TOO_SMALL =
            4 /**< 集中許容量が、1 パケットの最大長を全経路へ送る量より小さい。 */
    } potr_internal_send_rate_state;

    /** 送信の速さの制限で使う値です。 */
    typedef struct potr_internal_send_rate_config
    {
        uint64_t rate;               /**< 速度 [bit/s]。制限しない場合と、判定できない場合は 0 です。 */
        uint32_t burst_size;         /**< 集中許容量 [byte]。制限しない場合と、判定できない場合は 0 です。 */
        uint32_t minimum_burst_size; /**< 集中許容量の下限 [byte]。制限する場合と、小さすぎる場合だけ格納します。 */
    } potr_internal_send_rate_config;

    /**
     *  @brief          送信の速さの制限で使う値を、global とサービスの値から求めます。
     *  @param[in]      service     サービス定義。NULL は不可。
     *  @param[in]      global      グローバル設定。NULL は不可。
     *  @param[in]      errors      段階 3 の誤り記録。構造体の直接指定では NULL を指定します。
     *  @param[out]     config_out  求めた値。NULL は不可。
     *  @return         判定の結果。
     *
     *  集中許容量の下限は「(共通ヘッダー長 + max_payload) × 経路の数」です。\n
     *  経路の数は、src_addr または dst_addr を指定した経路の数です。どちらも指定しない構成では 1 とします。\n
     *  max_payload に誤りがある場合は、下限と比べません。
     */
    extern potr_internal_send_rate_state
    potr_internal_config_resolve_send_rate(const potr_service_def *service, const potr_global_config *global,
                                           const potr_internal_config_field_errors *errors,
                                           potr_internal_send_rate_config *config_out);

    /**
     *  @brief          設定項目の時間幅と制御状態を検証します。
     *  @param[in]      spec 項目仕様。NULL は不可。
     *  @param[in]      is_service service 項目なら非 0、global 項目なら 0。
     *  @param[in]      setting 検証する時間幅設定。NULL は不可。
     *  @param[out]     issue_kind_out 不正理由の分類。NULL は不可。
     *  @return         有効なら非 0、無効なら 0。
     *
     *  構造体の直接検証と JSONC のデコードが同じ時間幅契約を使用します。
     *  内部共有状態を変更しないため、異なる出力先への呼び出しは並行して実行できます。
     */
    extern int potr_internal_config_validate_time_setting(const potr_internal_config_field_spec *spec, int is_service,
                                                          const potr_time_setting *setting,
                                                          potr_config_issue_kind *issue_kind_out);

    /**
     *  @brief          グローバル設定構造体の値域と項目間制約を検査します。
     *  @param[in]      global      検査対象のグローバル設定。NULL は不可。
     *  @param[in]      errors      段階 3 の誤り記録。構造体の直接検証では NULL を指定します。
     *  @param[in]      global_path 誤り報告時の基準 JSON Pointer。NULL の場合は "/global" を使用します。
     *  @param[in,out]  reporter    誤り報告先。NULL 可。
     *  @return         誤りが 0 件なら POTR_OK、1 件以上見つけた場合は POTR_ERR_INVALID_CONFIG、
     *                  global が NULL なら POTR_ERR_INVALID_ARGUMENT、経路構築でメモリ不足時は POTR_ERR_OUT_OF_MEMORY。
     */
    extern int potr_internal_config_check_global(const potr_global_config *global,
                                                 const potr_internal_config_field_errors *errors,
                                                 const char *global_path, potr_internal_config_reporter *reporter);

    /**
     *  @brief          サービス定義構造体の制約・経路・認証組み合わせ・役割依存条件を検査します。
     *  @param[in]      global         グローバル設定。NULL は不可。
     *  @param[in]      service        検査対象のサービス定義。NULL は不可。
     *  @param[in]      roles          検査する役割の論理和 (POTR_CONFIG_ROLE_*。0 は役割依存条件を省く)。
     *  @param[in]      self_member_id 自局のメンバー ID。0 は自局が分からないことを表します。
     *                                 GROUP の固定の相手の数を max_peers と比べるときに、自局を除くために使います。
     *  @param[in]      is_json_config JSONC 読み込み由来なら非 0、potr_service_open() からの直接渡しなら 0。
     *  @param[in]      has_ca_file    認証で ca_file が存在する場合に非 0 (is_json_config == 0 の場合は構造体から判定可)。
     *  @param[in]      errors         段階 3 の誤り記録。直接検証時は NULL。
     *  @param[in]      service_path   誤り報告時の基準 JSON Pointer (例: "/services/1001" または "")。
     *  @param[in]      has_service_id 報告時の service_id 付与フラグ。
     *  @param[in]      service_id     サービス ID。
     *  @param[in,out]  reporter       誤り報告先。NULL 可。
     *  @return         誤り 0 件なら POTR_OK、1 件以上なら POTR_ERR_INVALID_CONFIG、
     *                  引数不正時は POTR_ERR_INVALID_ARGUMENT、メモリ不足時は POTR_ERR_OUT_OF_MEMORY。
     */
    extern int potr_internal_config_check_service(const potr_global_config *global, const potr_service_def *service,
                                                  uint32_t roles, uint32_t self_member_id, int is_json_config,
                                                  int has_ca_file, const potr_internal_config_field_errors *errors,
                                                  const char *service_path, int has_service_id, int64_t service_id,
                                                  potr_internal_config_reporter *reporter);

    /**
     *  @brief          構造体の直接渡し (potr_service_open) 向けに global と service の両方を検査します。
     *  @param[in]      global         グローバル設定。NULL は不可。
     *  @param[in]      service        サービス定義。NULL は不可。
     *  @param[in]      role           開く役割 (POTR_ROLE_SENDER、POTR_ROLE_RECEIVER、または POTR_ROLE_MEMBER)。
     *  @param[in]      self_member_id 自局のメンバー ID。GROUP 以外の種別では 0。
     *  @param[in,out]  reporter       誤り報告先。NULL 可。
     *  @return         誤り 0 件なら POTR_OK、1 件以上なら POTR_ERR_INVALID_CONFIG、
     *                  引数不正時は POTR_ERR_INVALID_ARGUMENT、メモリ不足時は POTR_ERR_OUT_OF_MEMORY。
     */
    extern int potr_internal_config_check_all(const potr_global_config *global, const potr_service_def *service,
                                              potr_role role, uint32_t self_member_id,
                                              potr_internal_config_reporter *reporter);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_PROTOCOL_CONFIG_CHECK_H */
