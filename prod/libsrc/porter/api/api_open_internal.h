/**
 *******************************************************************************
 *  @file           api_open_internal.h
 *  @brief          検証済み設定からサービスを開く内部エントリを定義します。
 *******************************************************************************
 */

#ifndef POTR_API_OPEN_INTERNAL_H
#define POTR_API_OPEN_INTERNAL_H

#include <porter/porter_type.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
     *  @brief          検証済みのグローバル設定とサービス定義からサービスを開きます。
     *  @param[in]      global      検証済みのグローバル設定。NULL は不可。
     *  @param[in]      service     検証済みのサービス定義。NULL は不可。
     *  @param[in]      role        開く役割 (POTR_ROLE_SENDER または POTR_ROLE_RECEIVER)。
     *  @param[in]      member_id   自局のメンバー ID。片方向種別では 0 を指定します。
     *  @param[in]      bind_addrs  経路ごとの bind する自局 IPv4 アドレスの配列。自動で決める場合は NULL を指定します。
     *  @param[in]      bind_addr_count bind_addrs の要素数。bind_addrs が NULL の場合は 0 を指定します。
     *  @param[in]      blocks      最初の閉塞の一覧。閉塞しない場合は NULL を指定します。
     *  @param[in]      block_count blocks の要素数。blocks が NULL の場合は 0 を指定します。
     *  @param[in]      callback    受信コールバック。
     *  @param[out]     handle      成功時にハンドルを格納するポインター。NULL は不可。
     *  @param[in]      trace_config_path 通信記録の専用ファイルのパス。NULL の場合は通信記録を利用しません。
     *                              空文字列と、OS が扱えない長さのパスは POTR_ERR_INVALID_ARGUMENT。
     *  @return         POTR_OK または POTR_ERR_*。
     *
     *  設定ファイル読み込み側 (段階 1..4 済み) と potr_service_open() (構造体検査後に呼び出し) が共用します。
     */
    extern int api_service_open_validated(const potr_global_config *global, const potr_service_def *service,
                                          potr_role role, uint32_t member_id, const char *const *bind_addrs,
                                          size_t bind_addr_count, const potr_block_entry *blocks, size_t block_count,
                                          potr_recv_fn callback, potr_context **handle, const char *trace_config_path);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_API_OPEN_INTERNAL_H */
