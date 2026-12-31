/**
 *******************************************************************************
 *  @file           porter_spec.h
 *  @brief          動的リンク用 porter ライブラリの API を公開します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  このライブラリは UDP/IP を用いたプラットフォーム間通信を提供します。\n
 *  Linux / Windows クロスプラットフォーム対応の DLL として提供されます。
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

#ifndef PORTER_SPEC_H
#define PORTER_SPEC_H

#include <porter/porter_result.h>
#include <porter/porter_type.h>
#include <porter/porter_export.h>
#include <cplat/trace/tracer.h>

/**
 *  @ingroup        PORTER_PUBLIC_API
 *  @{
 */

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
     *  @brief          設定構造体から指定サービスを開きます。
     *  @param[in]      global      グローバル設定構造体へのポインター。NULL を渡してはなりません。
     *  @param[in]      service     サービス定義構造体へのポインター。NULL を渡してはなりません。
     *  @param[in]      role        役割種別。POTR_ROLE_SENDER、POTR_ROLE_RECEIVER、または POTR_ROLE_MEMBER。
     *  @param[in]      member_id   自局のメンバー ID。片方向種別および移行の間の旧種別では 0 を指定します。
     *                              GROUP 種別では名簿に含まれる 1〜UINT32_MAX の値を指定します。
     *  @param[in]      bind_addrs  経路ごとの bind する自局 IPv4 アドレスの配列。自動で決める場合は NULL を指定します。
     *                              片方向種別では NULL のみを受け付けます。
     *  @param[in]      bind_addr_count bind_addrs の要素数。bind_addrs が NULL の場合は 0 を指定します。
     *  @param[in]      blocks      開いた時点で閉塞する対象の一覧。閉塞しない場合は NULL を指定します。
     *                              一覧と文字列は、本関数が戻った後に解放できます。
     *  @param[in]      block_count blocks の要素数。blocks が NULL の場合は 0 を指定します。
     *  @param[in]      callback    イベント発生時に呼び出されるコールバック関数 (potr_recv_fn)。
     *                              POTR_ROLE_RECEIVER と POTR_ROLE_MEMBER の場合は必須。データ受信・接続検知・切断検知を受け取る。
     *                              POTR_ROLE_SENDER の場合は NULL を指定します。NULL 以外を指定すると POTR_ERR_INVALID_ARGUMENT を返します。\n
     *                              ただし POTR_TYPE_TCP_BIDIR および POTR_TYPE_UNICAST_BIDIR では
     *                              SENDER にもコールバックが必須。これらの種別では POTR_ROLE_SENDER でも
     *                              callback が NULL の場合は失敗を返します。
     *  @param[out]     handle      成功時にセッション ハンドルを格納するポインター。NULL を渡してはなりません。
     *  @param[in]      trace_config_path 通信記録の専用ファイルのパス (UTF-8)。NULL の場合は、このサービスで通信記録を利用しません。\n
     *                              空文字列、または OS が扱えない長さのパスを指定すると POTR_ERR_INVALID_ARGUMENT を返します。\n
     *                              相対パスは、プロセスのカレント ディレクトリを基準にします。\n
     *                              文字列は内部で複製するため、呼び出しの後に解放できます。
     *  @retval         POTR_OK                    サービスを開きました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT  引数 (NULL、未定義の役割、役割とコールバックの組み合わせ、
     *                                             空文字列か長すぎる trace_config_path、または blocks の内容) が不正です。
     *  @retval         POTR_ERR_INVALID_CONFIG    設定構造体の値、または証明書と鍵の形式・組み合わせが不正です。誤りは ERROR のトレースへ出力します。
     *                                             相手へ送る証明書の一覧が 16,384 バイトを超える場合も含みます。
     *  @retval         POTR_ERR_UNSUPPORTED       通信種別が未対応か、種別が対応していない単位の閉塞を指定しました。
     *  @retval         POTR_ERR_NOT_FOUND         名簿にないメンバー ID か自局の閉塞を指定しました。
     *  @retval         POTR_ERR_OUT_OF_MEMORY     内部バッファーを確保できません。
     *  @retval         POTR_ERR_IO                アドレス解決、ソケット操作、または認証ファイルの読み取りに失敗しました。
     *                                             使うアドレスとポートを、ほかのプロセスやサービスが使用している場合も含みます。
     *  @retval         POTR_ERR_UNKNOWN           スレッド生成などの分類不能な内部処理に失敗しました。
     *
     *  設定構造体からサービス定義を取得し、UDP ソケットを初期化します。\n
     *  role と callback の組み合わせが不正な場合は POTR_ERR_INVALID_ARGUMENT を返します。\n
     *  @p blocks の閉塞は、最初のパケットを送受信する前に効きます。指定できる単位は potr_service_block() と同じです。\n
     *  同じ単位の重複は 1 件にまとめます。\n
     *  @p trace_config_path を指定すると、専用ファイルを読み、以後 1 秒ごとに変更を確かめて、通信記録の設定に従います。
     *  専用ファイルがない場合と、解析できない場合も、サービスを開きます (記録を始めず、解析できない理由をトレースへ出力します)。\n
     *  role と設定の IP アドレスが不整合で bind に失敗した場合は POTR_ERR_IO を返します。\n
     *  通信種別・役割に応じて以下のソケット設定を行います。
     *
     *  Table: 通信種別と役割ごとのソケット設定
     *
     *  | 通信種別              | 役割     | bind アドレス     | bind ポート   |
     *  | --------------------- | -------- | ----------------- | ------------- |
     *  | POTR_TYPE_UNICAST     | 送信者   | src_addr          | src_port      |
     *  | POTR_TYPE_UNICAST     | 受信者   | dst_addr          | dst_port      |
     *  | POTR_TYPE_MULTICAST   | 送信者   | src_addr          | src_port      |
     *  | POTR_TYPE_MULTICAST   | 受信者   | INADDR_ANY        | dst_port      |
     *  | POTR_TYPE_BROADCAST   | 送信者   | src_addr          | src_port      |
     *  | POTR_TYPE_BROADCAST   | 受信者   | INADDR_ANY        | dst_port      |
     *  | POTR_TYPE_UNICAST_RAW_GROUP | 参加者 | 自局のアドレス | port       |
     *
     *  POTR_TYPE_UNICAST_RAW_GROUP の自局のアドレスは、bind_addrs で渡したアドレスです。渡さない経路では、
     *  名簿 (members) の自局の固定アドレス、または範囲に含まれる自局のインターフェイスのアドレスを使います。\n
     *  表にない通信種別 (POTR_TYPE_UNICAST_RAW_GROUP を除く RAW 系、POTR_TYPE_UNICAST_BIDIR、POTR_TYPE_UNICAST_BIDIR_N1、POTR_TYPE_TCP、POTR_TYPE_TCP_BIDIR) の bind は、@ref potr_type の説明と設定ファイルの項目の説明に従います。
     *
     *  POTR_ROLE_RECEIVER と POTR_ROLE_MEMBER の場合、内部で受信スレッドを起動します。
     *
     *  時間設定 (potr_time_setting) のメンバーは、ゼロ初期化では POTR_TIME_CONTROL_VALUE の 0 秒になり、
     *  既定値や上位設定の継承を意味しません。0 秒を受け付けない項目は、時間幅か制御状態を明示してください。
     *
     *  @par            使用例 (受信者)
        @code{.c}
        void on_recv(int64_t service_id, potr_peer_id peer_id,
                     potr_event event, const void *data, size_t size) {
            (void)peer_id;  // 1:1 モードでは常に POTR_PEER_NA
            if (event == POTR_EVENT_CONNECTED)
                printf("service %" PRId64 ": connected\n", service_id);
            else if (event == POTR_EVENT_DISCONNECTED)
                printf("service %" PRId64 ": disconnected\n", service_id);
            else
                printf("service %" PRId64 ": received %zu bytes\n", service_id, size);
        }

        potr_global_config global = {0};
        global.window_size        = 16;
        global.max_payload        = 1376;
        global.udp_health_interval.value.tv_sec = 3;
        global.udp_health_interval.value.tv_nsec = 0;
        global.udp_health_interval.control = POTR_TIME_CONTROL_VALUE;
        global.udp_health_timeout.value.tv_sec = 10;
        global.udp_health_timeout.value.tv_nsec = 0;
        global.udp_health_timeout.control = POTR_TIME_CONTROL_VALUE;
        global.tcp_health_interval.value.tv_sec = 10;
        global.tcp_health_interval.value.tv_nsec = 0;
        global.tcp_health_interval.control = POTR_TIME_CONTROL_VALUE;
        global.tcp_health_timeout.value.tv_sec = 31;
        global.tcp_health_timeout.value.tv_nsec = 0;
        global.tcp_health_timeout.control = POTR_TIME_CONTROL_VALUE;
        global.flow_control_request_interval =
            (potr_time_setting){.value = {0, 200000000}, .control = POTR_TIME_CONTROL_VALUE};
        global.flow_control_request_lifetime =
            (potr_time_setting){.value = {1, 0}, .control = POTR_TIME_CONTROL_VALUE};
        global.flow_control_grace =
            (potr_time_setting){.value = {0, 200000000}, .control = POTR_TIME_CONTROL_VALUE};
        global.group_key_renew_interval =
            (potr_time_setting){.value = {3600, 0}, .control = POTR_TIME_CONTROL_VALUE};
        global.max_message_size   = 65535;
        global.send_queue_depth   = 64;

        potr_service_def service = {0};
        service.service_id = 1001;
        service.type       = POTR_TYPE_UNICAST;
        service.dst_port   = 49001;
        service.group_failback = (potr_time_setting){.control = POTR_TIME_CONTROL_INHERIT};
        service.health_interval = (potr_time_setting){.control = POTR_TIME_CONTROL_INHERIT};
        service.health_timeout = (potr_time_setting){.control = POTR_TIME_CONTROL_INHERIT};
        service.reconnect_interval = (potr_time_setting){.control = POTR_TIME_CONTROL_DISABLED};
        service.connect_timeout = (potr_time_setting){.control = POTR_TIME_CONTROL_OS_DEFAULT};
        service.flow_control_request_interval = (potr_time_setting){.control = POTR_TIME_CONTROL_INHERIT};
        service.flow_control_request_lifetime = (potr_time_setting){.control = POTR_TIME_CONTROL_INHERIT};
        service.flow_control_grace = (potr_time_setting){.control = POTR_TIME_CONTROL_INHERIT};
        service.group_key_renew_interval = (potr_time_setting){.control = POTR_TIME_CONTROL_INHERIT};
        cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
        cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

        potr_context * handle;
        if (potr_service_open(&global, &service,
                            POTR_ROLE_RECEIVER, 0, NULL, 0, NULL, 0, on_recv, &handle, NULL) == POTR_OK) {
            // 受信待機中 (受信スレッドが動作)
            potr_service_close(handle);
        }
        @endcode
     *
     *  @par            使用例 (送信者)
        @code{.c}
        potr_global_config global = {0};
        global.window_size        = 16;
        global.max_payload        = 1376;
        global.udp_health_interval.value.tv_sec = 3;
        global.udp_health_interval.value.tv_nsec = 0;
        global.udp_health_interval.control = POTR_TIME_CONTROL_VALUE;
        global.udp_health_timeout.value.tv_sec = 10;
        global.udp_health_timeout.value.tv_nsec = 0;
        global.udp_health_timeout.control = POTR_TIME_CONTROL_VALUE;
        global.tcp_health_interval.value.tv_sec = 10;
        global.tcp_health_interval.value.tv_nsec = 0;
        global.tcp_health_interval.control = POTR_TIME_CONTROL_VALUE;
        global.tcp_health_timeout.value.tv_sec = 31;
        global.tcp_health_timeout.value.tv_nsec = 0;
        global.tcp_health_timeout.control = POTR_TIME_CONTROL_VALUE;
        global.flow_control_request_interval =
            (potr_time_setting){.value = {0, 200000000}, .control = POTR_TIME_CONTROL_VALUE};
        global.flow_control_request_lifetime =
            (potr_time_setting){.value = {1, 0}, .control = POTR_TIME_CONTROL_VALUE};
        global.flow_control_grace =
            (potr_time_setting){.value = {0, 200000000}, .control = POTR_TIME_CONTROL_VALUE};
        global.group_key_renew_interval =
            (potr_time_setting){.value = {3600, 0}, .control = POTR_TIME_CONTROL_VALUE};
        global.max_message_size   = 65535;
        global.send_queue_depth   = 64;

        potr_service_def service = {0};
        service.service_id = 1001;
        service.type       = POTR_TYPE_UNICAST;
        service.dst_port   = 49001;
        service.group_failback = (potr_time_setting){.control = POTR_TIME_CONTROL_INHERIT};
        service.health_interval = (potr_time_setting){.control = POTR_TIME_CONTROL_INHERIT};
        service.health_timeout = (potr_time_setting){.control = POTR_TIME_CONTROL_INHERIT};
        service.reconnect_interval = (potr_time_setting){.control = POTR_TIME_CONTROL_DISABLED};
        service.connect_timeout = (potr_time_setting){.control = POTR_TIME_CONTROL_OS_DEFAULT};
        service.flow_control_request_interval = (potr_time_setting){.control = POTR_TIME_CONTROL_INHERIT};
        service.flow_control_request_lifetime = (potr_time_setting){.control = POTR_TIME_CONTROL_INHERIT};
        service.flow_control_grace = (potr_time_setting){.control = POTR_TIME_CONTROL_INHERIT};
        service.group_key_renew_interval = (potr_time_setting){.control = POTR_TIME_CONTROL_INHERIT};
        cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
        cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

        potr_context * handle;
        if (potr_service_open(&global, &service,
                            POTR_ROLE_SENDER, 0, NULL, 0, NULL, 0, NULL, &handle, NULL) == POTR_OK) {
            potr_service_send(handle, POTR_PEER_NA, "hello", 5, 0, NULL);
            potr_service_close(handle);
        }
        @endcode
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    POTR_EXPORT extern int POTR_API potr_service_open(const potr_global_config *global, const potr_service_def *service,
                                                      potr_role role, uint32_t member_id, const char *const *bind_addrs,
                                                      size_t bind_addr_count, const potr_block_entry *blocks,
                                                      size_t block_count, potr_recv_fn callback, potr_context **handle,
                                                      const char *trace_config_path);

    /**
     *  @brief          設定ファイルから指定サービスを開きます。
     *  @param[in]      config_path 設定ファイルのパス (UTF-8)。NULL を渡してはなりません。
     *  @param[in]      service_id  開くサービスの ID。
     *  @param[in]      role        役割種別。POTR_ROLE_SENDER、POTR_ROLE_RECEIVER、または POTR_ROLE_MEMBER。
     *  @param[in]      member_id   自局のメンバー ID。片方向種別および移行の間の旧種別では 0 を指定します。
     *                              GROUP 種別では名簿に含まれる 1〜UINT32_MAX の値を指定します。
     *  @param[in]      bind_addrs  経路ごとの bind する自局 IPv4 アドレスの配列。自動で決める場合は NULL を指定します。
     *                              片方向種別では NULL のみを受け付けます。
     *  @param[in]      bind_addr_count bind_addrs の要素数。bind_addrs が NULL の場合は 0 を指定します。
     *  @param[in]      blocks      開いた時点で閉塞する対象の一覧。閉塞しない場合は NULL を指定します。
     *                              一覧と文字列は、本関数が戻った後に解放できます。
     *  @param[in]      block_count blocks の要素数。blocks が NULL の場合は 0 を指定します。
     *  @param[in]      callback    イベント発生時に呼び出されるコールバック関数 (potr_recv_fn)。
     *                              POTR_ROLE_RECEIVER と POTR_ROLE_MEMBER の場合は必須。データ受信・接続検知・切断検知を受け取る。
     *                              POTR_ROLE_SENDER の場合は NULL を指定します。NULL 以外を指定すると POTR_ERR_INVALID_ARGUMENT を返します。\n
     *                              ただし POTR_TYPE_TCP_BIDIR および POTR_TYPE_UNICAST_BIDIR では
     *                              SENDER にもコールバックが必須。これらの種別では POTR_ROLE_SENDER でも
     *                              callback が NULL の場合は失敗を返します。
     *  @param[out]     handle      成功時にセッション ハンドルを格納するポインター。NULL を渡してはなりません。
     *  @retval         POTR_OK                    サービスを開きました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT  引数 (NULL、未定義の役割、役割とコールバックの組み合わせ、または blocks の内容) が不正です。
     *  @retval         POTR_ERR_INVALID_CONFIG    設定ファイルの内容、または証明書と鍵の形式・組み合わせが不正です。誤りは ERROR のトレースへ出力します。
     *                                             相手へ送る証明書の一覧が 16,384 バイトを超える場合も含みます。
     *  @retval         POTR_ERR_UNSUPPORTED       通信種別が未対応か、種別が対応していない単位の閉塞を指定しました。
     *  @retval         POTR_ERR_NOT_FOUND         指定したサービス ID がないか、名簿にないメンバー ID か自局の閉塞を指定しました。
     *  @retval         POTR_ERR_OUT_OF_MEMORY     メモリまたは内部バッファーを確保できません。
     *  @retval         POTR_ERR_IO                設定ファイル、認証ファイル、アドレス解決、またはソケット操作に失敗しました。
     *                                             使うアドレスとポートを、ほかのプロセスやサービスが使用している場合も含みます。
     *  @retval         POTR_ERR_UNKNOWN           スレッド生成などの分類不能な内部処理に失敗しました。
     *
     *  設定ファイルを解析してサービス定義を取得し、potr_service_open() を呼び出します。\n
     *  通信記録の専用ファイルは、potr_trace_config_path_derive() と同じ規則で @p config_path から導きます。
     *  導いたパスが OS の扱える長さを超える場合は、サービスを開き、通信記録を利用せず、理由をトレースへ 1 回出力します。\n
     *  role と callback の組み合わせが不正な場合は POTR_ERR_INVALID_ARGUMENT を返します。\n
     *  @p blocks の閉塞は、最初のパケットを送受信する前に効きます。指定できる単位は potr_service_block() と同じです。\n
     *  同じ単位の重複は 1 件にまとめます。\n
     *  role と設定ファイルの IP アドレスが不整合で bind に失敗した場合は POTR_ERR_IO を返します。\n
     *  通信種別・役割に応じて以下のソケット設定を行います。
     *
     *  Table: 設定ファイル指定時の通信種別と役割ごとのソケット設定
     *
     *  | 通信種別              | 役割     | bind アドレス     | bind ポート   |
     *  | --------------------- | -------- | ----------------- | ------------- |
     *  | POTR_TYPE_UNICAST     | 送信者   | src_addr          | src_port      |
     *  | POTR_TYPE_UNICAST     | 受信者   | dst_addr          | dst_port      |
     *  | POTR_TYPE_MULTICAST   | 送信者   | src_addr          | src_port      |
     *  | POTR_TYPE_MULTICAST   | 受信者   | INADDR_ANY        | dst_port      |
     *  | POTR_TYPE_BROADCAST   | 送信者   | src_addr          | src_port      |
     *  | POTR_TYPE_BROADCAST   | 受信者   | INADDR_ANY        | dst_port      |
     *  | POTR_TYPE_UNICAST_RAW_GROUP | 参加者 | 自局のアドレス | port       |
     *
     *  POTR_TYPE_UNICAST_RAW_GROUP の自局のアドレスは、bind_addrs で渡したアドレスです。渡さない経路では、
     *  名簿 (members) の自局の固定アドレス、または範囲に含まれる自局のインターフェイスのアドレスを使います。\n
     *  表にない通信種別 (POTR_TYPE_UNICAST_RAW_GROUP を除く RAW 系、POTR_TYPE_UNICAST_BIDIR、POTR_TYPE_UNICAST_BIDIR_N1、POTR_TYPE_TCP、POTR_TYPE_TCP_BIDIR) の bind は、@ref potr_type の説明と設定ファイルの項目の説明に従います。
     *
     *  POTR_ROLE_RECEIVER と POTR_ROLE_MEMBER の場合、内部で受信スレッドを起動します。
     *
     *  @par            使用例 (受信者)
        @code{.c}
        void on_recv(int64_t service_id, potr_peer_id peer_id,
                     potr_event event, const void *data, size_t size) {
            (void)peer_id;  // 1:1 モードでは常に POTR_PEER_NA
            if (event == POTR_EVENT_CONNECTED)
                printf("service %" PRId64 ": connected\n", service_id);
            else if (event == POTR_EVENT_DISCONNECTED)
                printf("service %" PRId64 ": disconnected\n", service_id);
            else
                printf("service %" PRId64 ": received %zu bytes\n", service_id, size);
        }

        potr_context * handle;
        if (potr_service_open_from_config("porter-services.jsonc", 1001,
                                      POTR_ROLE_RECEIVER, 0, NULL, 0, NULL, 0, on_recv, &handle) == POTR_OK) {
            // 受信待機中 (受信スレッドが動作)
            potr_service_close(handle);
        }
        @endcode
     *
     *  @par            使用例 (送信者)
        @code{.c}
        potr_context * handle;
        if (potr_service_open_from_config("porter-services.jsonc", 1001,
                                      POTR_ROLE_SENDER, 0, NULL, 0, NULL, 0, NULL, &handle) == POTR_OK) {
            potr_service_send(handle, POTR_PEER_NA, "hello", 5, 0, NULL);
            potr_service_close(handle);
        }
        @endcode
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    POTR_EXPORT extern int POTR_API potr_service_open_from_config(const char *config_path, int64_t service_id,
                                                                  potr_role role, uint32_t member_id,
                                                                  const char *const *bind_addrs, size_t bind_addr_count,
                                                                  const potr_block_entry *blocks, size_t block_count,
                                                                  potr_recv_fn callback, potr_context **handle);

    /**
     *  @brief          メッセージを送信します。
     *  @param[in]      handle      potr_service_open() で取得したセッション ハンドル。
     *  @param[in]      peer_id     送信先ピア識別子。\n
     *                              N:1 モード: 有効なピア ID (`POTR_PEER_NA` / `POTR_PEER_ALL` 以外) を指定します。\n
     *                              N:1 モード: POTR_PEER_ALL を指定すると全接続ピアへ一斉送信します。\n
     *                              N:1 モード: POTR_PEER_NA を指定すると POTR_ERR_INVALID_ARGUMENT を返します。\n
     *                              GROUP: 有効なピア ID を指定すると、その相手へ送信します。固定の相手には、接続の有無によらず送信します。\n
     *                              GROUP: POTR_PEER_ALL を指定すると、固定の相手の全員と、認識済みの範囲の端局へ送信します。\n
     *                              GROUP: POTR_PEER_NA を指定すると POTR_ERR_INVALID_ARGUMENT を返します。\n
     *                              そのほかの通信種別: POTR_PEER_NA または POTR_PEER_ALL を指定します (通常は POTR_PEER_NA を使用)。
     *  @param[in]      data        送信するメッセージへのポインター。NULL を渡してはなりません。
     *  @param[in]      size        送信するメッセージのバイト数。1 以上、かつ global の max_message_size 以下。範囲外の場合は POTR_ERR_INVALID_ARGUMENT を返します。
     *  @param[in]      flags       送信オプション フラグ。以下のフラグを論理和で組み合わせて指定します。
     *                              0 を指定すると非圧縮・非ブロッキング送信になります。ただし RAW 系の通信種別は、指定によらず常にブロッキング送信です。
     *  @param[in,out]  results     相手ごとの送信結果を受け取る構造体へのポインター。不要な場合は NULL を指定できます。
     *                              呼び出し側が items と capacity を設定して渡し、porter が total に全対象件数を格納し、
     *                              items の先頭から min(capacity, total) 件へ peer_id と結果の組を書き込みます。
     *                              片方向および共通宛先への送信では total に 0 を格納します。
     *
     *  Table: 送信オプション フラグ
     *
     *                              | フラグ                | 説明                                     |
     *                              | --------------------- | ---------------------------------------- |
     *                              | `POTR_SEND_COMPRESS`  | メッセージを圧縮して送信します。         |
     *                              | `POTR_SEND_BLOCKING`  | ブロッキング送信を行います。             |
     *
     *  @retval         POTR_ERR_INVALID_HANDLE ハンドルが未登録または終了済みです。
     *  @retval         POTR_OK                 メッセージを送信キューへ登録しました。ブロッキング送信では、OS への送出まで終えました。
     *                                          相手に届いたことは表しません。TCP では、届いたかどうかを
     *                                          potr_service_close() の戻り値で確かめられます。
     *  @retval         POTR_ERR_INVALID_ARGUMENT  引数または peer_id が不正です。
     *  @retval         POTR_ERR_UNSUPPORTED    片方向の受信専用サービスへ送信を要求しました。
     *  @retval         POTR_ERR_DISCONNECTED   送信先が論理 CONNECTED 前または切断中です (認証失敗の基準到達で停止したサービスを含みます)。
     *                                          N:1 モードと GROUP の全員送信で、対象が 0 人の場合も返します。全員への送信に
     *                                          失敗した場合は、最初の失敗のコードを返します。\n
     *                                          GROUP の固定の相手には未接続でも送信するため、未接続だけを理由に返しません。
     *                                          証明書方式の GROUP では、鍵が未確立の相手への送信で返します。
     *                                          ブロッキング送信では、登録の後に、TCP のどの path にも書き込めなかった場合、
     *                                          N:1 モードと GROUP で宛先のピアへ送れる経路がない場合、送出の前に宛先のピアを
     *                                          切断した場合も返します。TCP では、登録の後に全 path が切断された場合も、
     *                                          つなぎ直した接続では送らずに返します。
     *  @retval         POTR_ERR_BLOCKED        送信先の相手またはサービスを閉塞しています。全員送信では、サービスを閉塞しているか、
     *                                          閉塞した相手を除くと対象が 0 人になる場合に返します。
     *                                          ブロッキング送信では、待機中に閉塞した場合も返します。
     *  @retval         POTR_ERR_PARTIAL        GROUP の全員送信、または N:1 モードの POTR_SEND_BLOCKING を指定した全員送信で、
     *                                          一部の相手への送信に失敗しました (results に相手ごとの結果を格納)。
     *  @retval         POTR_ERR_NOT_FOUND       N:1 モードまたは GROUP で指定したピアが存在しません (解放済みの範囲の端局を含みます)。
     *  @retval         POTR_ERR_FULL            POTR_SEND_BLOCKING を指定しない送信で、送信キューにメッセージの全フラグメントを
     *                                           登録できる空きがありません。N:1 モードでは、宛先のピアがフロー制御で
     *                                           抑制中の場合も返します。メッセージは 1 つも登録していません。
     *  @retval         POTR_ERR_OUT_OF_MEMORY   全ピア送信用、圧縮用、または抑制中のピア宛ての保留用の一時領域を
     *                                           確保できないか、通知領域を確保できずにサービスを継続できません。
     *  @retval         POTR_ERR_CANCELED        終了処理によって送信を中止しました。ブロッキング送信では、サービスを閉じる期限
     *                                           (close_timeout) を過ぎ、待っていたメッセージを捨てた場合も返します。
     *  @retval         POTR_ERR_IO              再送をしない UDP で、送出がすべての経路で OS に拒まれました。
     *                                           または、時刻の取得の失敗などで、サービスを継続できません。
     *  @retval         POTR_ERR_UNKNOWN         圧縮などの分類不能な内部処理に失敗したか、分類不能な原因で
     *                                           サービスを継続できません。
     *  @note           サービスを継続できない場合は、以後の呼び出しでも、その原因のコードを返し続けます。
     *
     *  通信種別に応じて以下の宛先へ UDP パケットを送信します。
     *
     *  Table: 通信種別ごとの UDP パケット送信先
     *
     *  | 通信種別              | 送信先                                     |
     *  | --------------------- | ------------------------------------------ |
     *  | POTR_TYPE_UNICAST     | 接続相手の dst_port 宛にユニキャスト送信   |
     *  | POTR_TYPE_MULTICAST   | multicast_group:dst_port へ送信            |
     *  | POTR_TYPE_BROADCAST   | broadcast_addr:dst_port へ送信             |
     *  | POTR_TYPE_UNICAST_BIDIR_N1 | peer_id で指定したピアへ送信          |
     *  | POTR_TYPE_UNICAST_RAW_GROUP | peer_id で指定した相手の port 宛にユニキャスト送信 |
     *
     *  flags に `POTR_SEND_COMPRESS` を指定した場合、内部で圧縮処理を行ってから送信します。\n
     *  圧縮後のサイズが元のサイズ以上になった場合は、自動的に非圧縮で送信します。\n
     *  受信側の potr_recv_fn には、展開済みの元メッセージが渡されます。\n
     *  送受信ともにフラグメント化と組み合わせて使用できます。
     *
     *  @par            非ブロッキング送信 (flags に POTR_SEND_BLOCKING を指定しない場合)
     *  メッセージを内部送信キューに登録して即座に返ります。\n
     *  実際の sendto はバックグラウンド送信スレッドが非同期に実行します。\n
     *  キューにメッセージの全フラグメントを登録できる空きがない場合は、待機せず、1 つも登録せずに
     *  POTR_ERR_FULL を返します。POTR_PEER_ALL の送信は、全ピアの分を登録できる空きがなければ、
     *  どのピア宛も登録しません。\n
     *  POTR_ERR_FULL を受けた場合の再送信は利用側が判断します。porter は受け付けなかったメッセージを保持しません。\n
     *  フラグメントの数が send_queue_depth を超えるメッセージは、常に POTR_ERR_FULL になります。\n
     *  相手がフロー制御で抑制を要求している間は、送信スレッドが新しい DATA の送出を止めるため、
     *  キューの空きが増えません。N:1 モードで宛先のピアが抑制中の場合は、キューの空きにかかわらず
     *  POTR_ERR_FULL を返します。
     *
     *  @par            ブロッキング送信 (flags に POTR_SEND_BLOCKING を指定した場合)
     *  本呼び出しのメッセージをキューへ登録し、その最後のフラグメントの sendto が完了するまで待機します。\n
     *  キューに空きがない場合は、空きが生じるまで待機してから登録します。\n
     *  相手がフロー制御で抑制を要求している間は、抑制の解除、要求の期限の経過、または
     *  potr_service_close() の開始まで sendto が行われないため、その間待機します。\n
     *  送信スレッドは登録順に sendto するため、本関数が返った時点で、自身のメッセージと、
     *  それ以前に登録されたメッセージの sendto は完了しています。\n
     *  自身のメッセージは、直前に登録された他のメッセージと同じパケットにまとめて送信される場合があります。\n
     *  登録した後に自身のメッセージを送出できなかった場合は、その理由の結果コードを返します。
     *  複数のフラグメントに分かれるメッセージでは、最初に送出できなかったフラグメントの理由です。\n
     *  並行する他のメッセージの成否は、戻り値に影響しません。\n
     *  UDP の sendto が、パケットを送ろうとしたすべての経路で OS に拒まれた場合の戻り値は、通信種別で異なります。
     *  OS の送信バッファーが期限までに空かなかった場合も、拒まれた場合と同じです。
     *
     *  Table: UDP の sendto の結果と戻り値
     *
     *  | 通信種別                                                          | すべての経路で拒まれた | 1 つ以上の経路で送れた |
     *  | ----------------------------------------------------------------- | ---------------------- | ---------------------- |
     *  | 再送をしない UDP (RAW の 3 種別と `POTR_TYPE_UNICAST_RAW_GROUP`)  | `POTR_ERR_IO`          | `POTR_OK`              |
     *  | 再送をする UDP                                                    | `POTR_OK`              | `POTR_OK`              |
     *
     *  - 「すべての経路」に、閉塞した経路と、優先グループの選択から外れた経路は含みません。
     *  - 再送をしない UDP では、分割したメッセージの断片のうち 1 つでもすべての経路で拒まれると POTR_ERR_IO です。
     *    残りの断片は送出します。
     *  - 再送をする UDP では、控えたデータを相手の要求に応じて再送します。
     *
     *  @note           圧縮フォーマットには raw DEFLATE (RFC 1951) を使用します。\n
     *                  Linux と Windows はともに cplat を通じて app/zlib を使用し、
     *                  同一フォーマットを出力するため、クロスプラットフォーム通信に対応します。\n
     *                  圧縮効果がない場合 (圧縮後サイズ >= 元サイズ) は、アプリケーションへの通知なしに
     *                  内部で非圧縮に切り替えて送信します。送受信のデータ内容に影響はありません。
     *
     *  @par            スレッド セーフ
     *  本関数は条件付きスレッド セーフです。\n
     *  同一 @p handle に対して、複数のスレッドから同時に呼び出せます。
     *  1 つのメッセージのフラグメントは、他のメッセージのフラグメントと交互に並ばずに送信されます。\n
     *  各スレッド内の送信順序は保たれ、スレッド間の順序はキューへの登録順になります。\n
     *  potr_service_close() と同時に呼び出せます。受付停止後の呼び出しは POTR_ERR_CANCELED を返します。\n
     *  通信種別を問わず、送信可能なサービスでは同一ハンドルのコールバック内からも呼び出せます。
     */
    POTR_EXPORT extern int POTR_API potr_service_send(potr_context *handle, potr_peer_id peer_id, const void *data,
                                                      size_t size, int flags, potr_send_results *results);

    /**
     *  @brief          指定ピアを切断します (N:1 モード専用)。
     *  @param[in]      handle      potr_service_open() で取得したセッション ハンドル。
     *  @param[in]      peer_id     切断するピアの識別子 (POTR_PEER_NA および POTR_PEER_ALL 以外)。
     *  @retval         POTR_ERR_OUT_OF_MEMORY 通知領域を確保できず、サービスを継続できません。
     *  @retval         POTR_ERR_DISCONNECTED 認証の失敗の数が基準に達し、サービスの受信を止めています。
     *  @retval         POTR_ERR_IO 時刻の取得の失敗などで、サービスを継続できません。
     *  @retval         POTR_ERR_UNKNOWN 分類不能な原因で、サービスを継続できません。
     *  @retval         POTR_ERR_CANCELED 正常終了の処理中のため受け付けません。
     *  @retval         POTR_ERR_INVALID_HANDLE ハンドルが未登録または終了済みです。
     *  @retval         POTR_OK                    指定ピアを切断しました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT  handle が NULL、または peer_id に POTR_PEER_NA / POTR_PEER_ALL を指定しました。
     *  @retval         POTR_ERR_NOT_FOUND         指定した peer_id のピアが存在しません。
     *  @retval         POTR_ERR_UNSUPPORTED       N:1 モード以外のサービスで呼び出しました。相手の状態は変わりません。
     *
     *  指定したピアへ FIN パケットを送信し、切断と同じ扱いにします。\n
     *  切断完了後に POTR_EVENT_DISCONNECTED コールバックが発火します。\n
     *  相手からの接続を拒み続ける操作ではありません。相手が動作を続けていれば、次の PING で再び接続します。
     *  通信を止め続ける場合は potr_service_block() を使います (対応する種別に限ります)。\n
     *  N:1 モード (`POTR_TYPE_UNICAST_BIDIR_N1`) 専用です。\n
     *  1:1 モードおよびその他の通信種別では POTR_ERR_UNSUPPORTED を返します。
     *  `POTR_TYPE_UNICAST_RAW_GROUP` も、相手を待たずに送り続ける種別で接続の概念がないため、対象外です。
     *
     *  @par            スレッド セーフ
     *  本関数は条件付きスレッド セーフです。\n
     *  同一 @p handle に対して、他のスレッドから potr_service_send() と本関数を同時に呼び出せます。\n
     *  potr_service_close() と同時に呼び出せます。受付停止後は POTR_ERR_CANCELED を返します。
     *
     *  コールバック内からも呼び出せます。切断通知は通知スレッドで後から実行され、本関数は通知完了を待ちません。
     */
    POTR_EXPORT extern int POTR_API potr_peer_disconnect(potr_context *handle, potr_peer_id peer_id);

    /**
     *  @brief          グループ鍵を替えることを求めます (証明書方式の一対多の送信者専用)。
     *  @param[in]      handle      potr_service_open() で取得したセッション ハンドル。
     *  @retval         POTR_OK                    鍵を替える処理を始めました。処理中の場合は、終わった後にもう 1 回行います。
     *  @retval         POTR_ERR_INVALID_ARGUMENT  handle が NULL です。
     *  @retval         POTR_ERR_INVALID_HANDLE    ハンドルが未登録または終了済みです。
     *  @retval         POTR_ERR_UNSUPPORTED       証明書方式の一対多の送信者ではありません。
     *  @retval         POTR_ERR_BLOCKED           サービス全体、またはすべての経路を閉塞しています。
     *  @retval         POTR_ERR_CANCELED          正常終了の処理中のため受け付けません。
     *  @return         サービスを継続できない場合は、その原因のコード (potr_service_send() と同じ) を返します。
     *
     *  失効リストを読み直し、確立済みの受信者の証明書を確かめ直して、合格した受信者にだけ新しいグループ鍵を配ります。\n
     *  不合格の受信者は、鍵を替えた後のデータを受け取れません。\n
     *  本関数は、処理の完了を待たずに戻ります。結果は診断ログに出力します。\n
     *  周期の処理を無効にした場合も使えます。
     *
     *  @par            スレッド セーフ
     *  本関数は条件付きスレッド セーフです。\n
     *  同一 @p handle に対して、複数のスレッドから同時に呼び出せます。コールバック内からも呼び出せます。\n
     *  potr_service_close() と同時に呼び出せます。受付停止後は POTR_ERR_CANCELED を返します。
     */
    POTR_EXPORT extern int POTR_API potr_service_renew_group_key(potr_context *handle);

    /**
     *  @brief          サービスを閉じます。
     *  @param[in]      handle  potr_service_open() で取得したセッション ハンドル。
     *  @retval         POTR_ERR_CANCELED 正常終了の処理中のため受け付けません。
     *  @retval         POTR_ERR_INVALID_HANDLE ハンドルが未登録または終了済みです。
     *  @retval         POTR_OK                    サービスを閉じました。TCP と再送を行う UDP で DATA を送る側では、サービスを
     *                                             開いてから送ったすべてのデータが相手に届いたことを確かめました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT  handle が NULL です。
     *  @retval         POTR_ERR_DISCONNECTED      サービスを閉じました。TCP と再送を行う UDP で、送信が POTR_OK を返したデータに、
     *                                             届かなかったものか、届いたことを確かめられないものがあります。
     *  @retval         POTR_ERR_TIMEOUT           サービスを閉じました。TCP と再送を行う UDP で、すべて届いたことを確かめる前に、
     *                                             サービスを閉じる絶対期限 (close_timeout) を超過しました。
     *                                             届いたことを確かめられないデータがある場合も、このコードを優先します。
     *  @retval         POTR_ERR_UNSUPPORTED       同一サービスの受信コールバック内から呼び出しました。handle は有効なままです。
     *  @retval         POTR_ERR_UNKNOWN           暗号化または同期などの分類不能な内部処理に失敗しました。
     *
     *  受信スレッドを停止し、ソケットをクローズしてリソースを解放します。\n
     *  マルチキャストの場合はグループから離脱します。\n
     *  資源回収後、handle は無効となり、以後の操作は POTR_ERR_INVALID_HANDLE を返します。
     *
     *  @note
     *
     *  本関数呼び出し時、POTR_EVENT_DISCONNECTED コールバックは発火しません。\n
     *  アプリケーション自身が明示的にサービスを閉じる操作は、接続状態変化イベントとして通知しない設計です。\n
     *  UDP 通信種別の送信者 (POTR_ROLE_SENDER) が本関数を呼び出した場合は、POTR_FLAG_FIN パケットが送信されます。
     *  送信キューの残りをすべて送った後に送信するため、送信の速さを制限するサービス (send_rate_limit) では、
     *  残りの量に応じて、本関数が戻るまでの時間が延びます。\n
     *  再送を行う UDP 通信種別 (POTR_TYPE_UNICAST、POTR_TYPE_MULTICAST、POTR_TYPE_BROADCAST、POTR_TYPE_UNICAST_BIDIR、
     *  POTR_TYPE_UNICAST_BIDIR_N1) で DATA を送る側は、残りのデータを相手の速さに合わせて送り切り、相手が最後まで
     *  受け取ったことを確かめてから、POTR_FLAG_FIN を送信します。\n
     *  受付済み API の回収、残りの送信、確認の全体で、global 設定 close_timeout から決めた 1 つの絶対期限を使います。
     *  期限を過ぎると、残りを捨てて POTR_ERR_TIMEOUT を返します。\n
     *  確かめている間に、相手から何も届かない時間が flow_control_request_lifetime 続いた場合は、期限まで待たずに、
     *  確かめられない相手とします。サービスを閉塞している場合と、相手とつながっていない場合は、待ちません。\n
     *  データを 1 件も送っていない場合は、確認も待ち合わせもせずに POTR_OK を返します。\n
     *  再送を行う UDP では、閉じるまでに次のことが 1 回でもあれば、後で残りがすべて届いても POTR_ERR_DISCONNECTED を返します。
     *
     *  - 受信側が求めた DATA を、再送できなかった。
     *  - 同じ相手が、途中の DATA を受け取らずに、先の DATA から受け取り直した。
     *  - POTR_TYPE_UNICAST、POTR_TYPE_UNICAST_BIDIR、POTR_TYPE_UNICAST_BIDIR_N1 で、受け取ったことを確かめられないまま、
     *    相手がいなくなった。
     *  - POTR_SEND_BLOCKING を指定しない送信で受け付けたデータを、送れずに捨てた。
     *
     *  POTR_TYPE_MULTICAST と POTR_TYPE_BROADCAST では、受信者が 1 つも見つからない場合と、途中で受信者がいなくなった
     *  場合は、届かなかったデータとして扱いません。\n
     *  RAW の UDP 通信種別と、DATA を送らない側では、届いたことを確かめず、close_timeout も使いません。\n
     *  TCP 通信種別 (POTR_TYPE_TCP / POTR_TYPE_TCP_BIDIR) では、終了開始時に global 設定 close_timeout
     *  から 1 つの絶対期限を決定し、受付済み API の通信待機の回収、送信キューの排出、protocol-level の
     *  POTR_FLAG_FIN 送信、および POTR_FLAG_FIN_ACK 待機で同じ期限を共有します (段階移行や再試行で期限を延長しません)。\n
     *  いずれかの段階で期限を超過した場合は、送信キューの中断と未送信データの破棄、通信待機の解除を行い、
     *  参照とスレッドをすべて回収してから POTR_ERR_TIMEOUT を返します。\n
     *  DATA を送る役割の TCP では、期限の中で、残りのデータの送信と相手の確認を最後まで行い、サービスを開いてから送った
     *  すべてのデータが届いたことを確かめた場合だけ POTR_OK を返します。途中で接続が切れてつなぎ直しても、
     *  切れる前のデータを忘れません。\n
     *  「届いた」とは、相手の porter がメッセージを受け取り、コールバックの待ち行列に入れた時点を指します。
     *  相手のコールバックの処理が終わったことは表しません。処理の完了を確かめる必要がある場合は、アプリケーションで返信を送ります。\n
     *  TCP では、次のデータを、届いたことを確かめられないデータとして扱います。
     *
     *  - 相手の確認を受ける前に、すべての TCP パスが切断されたデータ。切断の前に届いていた場合も含みます。
     *  - 送信キューに登録した後に、切断、閉塞、送信を続けられない異常によって送れずに捨てたデータ。
     *  - 相手が先に閉じた場合に、相手の確認を受けていないデータ。
     *  - 相手が、待ち行列の容量または max_message_size を超えたため、または展開できないために捨てたデータ。
     *
     *  エラーを返した送信のデータは、その送信で失敗を知らせているため、数えません。\n
     *  TCP では、相手端の正常な POTR_FLAG_FIN を受理済みの場合と、接続しているパスがない場合は、FIN 送信と FIN_ACK 待機を行いません。
     *  待機中に全 TCP パスが切断された場合は、期限を待たずに復帰します。\n
     *  close_timeout が 0 の場合も、同じ期限で各待機を打ち切り、使用中の資源を回収前に解放しません。
     *  送ったデータをまだ確かめていなければ、POTR_ERR_TIMEOUT を返します。\n
     *  いずれの場合も、相手側では POTR_EVENT_DISCONNECTED が発火します。\n
     *  通信記録を利用するサービスでは、通信スレッドの停止後に新しい記録の受付を終え、受付済みの記録の書き出しを
     *  最大 1 秒待ちます。書き終わらない場合は残りの記録を捨て、記録を担うスレッドの終了をさらに最大 1 秒待ちます
     *  (サービス 1 つあたり最長 2 秒)。記録の終了の失敗は戻り値に反映せず、トレースへ出力します。
     *
     *  @attention      受付停止前の API と登録済み通知の完了を待ってから通信資源を解放します。\n
     *                  同一ハンドルのコールバック内では、終了要求を設定せず POTR_ERR_UNSUPPORTED を返します。
     *
     *  @par            スレッド セーフ
     *  本関数は条件付きスレッド セーフです。\n
     *  異なる @p handle に対する操作は同時に実行できます。\n
     *  同一 @p handle の send、disconnect、close と並行して呼び出せます。\n
     *  進行中の後続 close は POTR_ERR_CANCELED、完了後は POTR_ERR_INVALID_HANDLE を返します。
     */
    POTR_EXPORT extern int POTR_API potr_service_close(potr_context *handle);

    /**
     *  @brief          porter 内部トレーサー ハンドルを返します。
     *  @return         成功時は共有ハンドル、生成できない場合と cplat の終了処理の開始後は NULL を返します。
     *
     *  porter ライブラリが内部で使用する cplat_tracer ハンドルを返します。\n
     *  本関数は potr_service_open() の前に呼び出すことができます。\n
     *  生成に失敗した後の呼び出しでは、再度の生成を試みます。成功後は同じハンドルを返します。
     *  利用側はハンドルを破棄しません。NULL の場合は設定と開始を行わず、必要なら後で再取得してください。\n
     *  取得したハンドルに対して cplat_tracer_set_stderr_level() と
     *  cplat_tracer_start() を呼び出すことで、stderr へのトレース出力を有効化できます。
     *
     *  @par            寿命と cplat の終了処理
     *  トレーサーは cplat の終了処理 (cplat_exit() や通常の終了) が解放します。\n
     *  終了処理の開始後は NULL を返し、トレーサーを再生成しません。\n
     *  終了処理より前に取得したハンドルを、終了処理の開始後に使わないでください。\n
     *  終了処理と並行して porter を使うスレッドを残さないでください。
     *
     *  @note           出力先の詳細度は、すべて CPLAT_TRACE_LEVEL_NONE (無効) が初期値です。\n
     *                  cplat_tracer_start() だけを呼び出しても、どこへも出力されません。\n
     *                  開始する前に、使用する出力先の詳細度を設定してください。
     *                  標準エラー出力は cplat_tracer_set_stderr_level()、ファイルは
     *                  cplat_tracer_set_file_level()、OS のログ基盤は cplat_tracer_set_os_level() です。\n
     *                  porter 自身は出力先を設定しません。出力先の選択は利用側の判断であり、
     *                  ライブラリが利用側の実行ファイルの配置先へログ ファイルを作らないためです。
     *
     *  @par            stderr 出力を有効にする例
        @code{.c}
        cplat_tracer *tracer = potr_tracer_get();
        cplat_tracer_set_stderr_level(tracer, CPLAT_TRACE_LEVEL_INFO);
        cplat_tracer_start(tracer);
        @endcode
     *
     *  @par            ログ フォーマット (stderr)
        @code
        YYYY-MM-DD HH:MM:SS.mmm L [file.c:line] message
        @endcode
     *  タイムスタンプは UTC。L はレベル文字 (C/E/W/I/V)。
     *
     *  @par            スレッド セーフ
     *  同時の初回呼び出しを含め、本関数はスレッド セーフです。
     */
    POTR_EXPORT cplat_tracer *POTR_API potr_tracer_get(void);

    /**
     *  @brief          設定ファイルから指定サービスの通信種別を取得します。
     *  @param[in]      config_path 設定ファイルのパス。
     *  @param[in]      service_id  照会するサービスの ID。
     *  @param[out]     type        成功時に通信種別 (potr_type) を格納するポインター。失敗時は変更しません。
     *  @retval         POTR_OK                    通信種別を取得しました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT  config_path または type が NULL です。
     *  @retval         POTR_ERR_INVALID_CONFIG    設定ファイルの内容が不正です。誤りは ERROR のトレースへ出力します。
     *  @retval         POTR_ERR_NOT_FOUND         指定したサービス ID がありません。
     *  @retval         POTR_ERR_OUT_OF_MEMORY     メモリを確保できません。
     *  @retval         POTR_ERR_IO                設定ファイルを開けない、または読み取りに失敗しました。
     *
     *  設定ファイルを解析して指定サービスの通信種別を返します。\n
     *  potr_service_open() の前に呼び出すことで、ロール・コールバックの要否を
     *  アプリケーション側で判断できます。\n
     *  本関数はソケットの作成や通信スレッドの起動を行いません。\n
     *  誤りがある場合は ERROR のトレースへ出力し、*type を変更しません。
     *
     *  @par            使用例
        @code{.c}
        potr_type type;
        if (potr_service_get_type("porter-services.jsonc", 1031, &type) == POTR_OK) {
            if (type == POTR_TYPE_UNICAST_BIDIR) {
                // unicast_bidir: コールバックが必須
                potr_service_open_from_config("porter-services.jsonc", 1031,
                                            POTR_ROLE_SENDER, 0, NULL, 0, NULL, 0, on_recv, &handle);
            }
        }
        @endcode
     *
     *  @par            スレッド セーフ
     *  本関数は条件付きスレッド セーフです。\n
     *  JSONC の解析はスレッドごとに独立した状態を使うため、ほかの解析と並行に実行できます。
     *  ほかの解析には、設定の読み込み・検証・列挙の解析と、同じプロセスで cJSON を直接呼ぶ解析
     *  (struct_meta_json_file_load() を含みます) が含まれます。\n
     *  この並行実行は、libcjson_app が同梱の cJSON 本体へ独自のパッチ (0003) を当て、誤りの位置をスレッド ローカルにしていることに依存します。
     *  パッチ 0003 の適用はビルド時に検査されます。パッチを当てていない cJSON とリンクした場合は成り立ちません。\n
     *  ロード後に cJSON_InitHooks() を解除・再差し替えしないでください。\n
     *  入力と出力先を共有する場合の同期は、利用側が行います。
     */
    POTR_EXPORT extern int POTR_API potr_service_get_type(const char *config_path, int64_t service_id, potr_type *type);

    /**
     *  @brief          設定ファイル全体を検証し、誤りを報告します。
     *  @param[in]      config_path 設定ファイルのパス (UTF-8)。
     *  @param[in]      options     検証の動作。NULL の場合は、役割に依存する条件をすべての役割で検査し、
     *                              コールバックを呼びません。
     *  @param[out]     issue_count 見つけた誤りの件数を格納するポインター。NULL 可。
     *                              戻り値によらず、関数が復帰する時点までに報告した件数を格納します
     *                              (引数の誤りでは 0)。
     *  @retval         POTR_OK                    誤りはありません。
     *  @retval         POTR_ERR_INVALID_CONFIG    設定に誤りがあります (*issue_count は 1 以上)。
     *  @retval         POTR_ERR_INVALID_ARGUMENT  config_path が NULL、options の roles に未定義のビット、
     *                                             または reserved が 0 でありません (*issue_count は 0)。
     *  @retval         POTR_ERR_IO                設定ファイル、または同じディレクトリにあるトレース専用ファイルを開けない、
     *                                             または読み取りに失敗しました。それまでに報告した誤りは有効です。
     *  @retval         POTR_ERR_OUT_OF_MEMORY     メモリを確保できません。それまでに報告した誤りは有効です。
     *
     *  global とすべてのサービスを検証し、誤りを見つけるたびに options->on_issue を呼びます。\n
     *  構文の誤りは 1 件だけ報告して検証を打ち切ります。読み取りの失敗とメモリ不足は、誤りを報告せずに打ち切ります。\n
     *  それ以外の誤りでは検証を続け、すべての誤りを報告します。前提の値が誤っている項目の間の制約は検査しません。\n
     *  検査は設定ファイルの内容だけで決まるものです。名前解決、ソケットの操作、証明書と鍵のファイルの読み込みは行いません。\n
     *  options->on_service は、ルートの構造の検査が完了し誤りがない場合に、同じ解析結果の各サービスの内容を書かれた順で 1 回通知します。\n
     *  各サービス本文の検査より前に通知し、そのサービスに誤りがあっても通知します。\n
     *  構文またはルートの構造の誤りでは通知せず、global の本文の誤りは通知を妨げません。\n
     *  メモリ不足で打ち切るまでの通知は有効ですが、サービス一覧の完成と検証の完了は保証しません。\n
     *  options->on_auth_file を指定した場合は、証明書方式のサービスの cert_file、key_file、ca_file、crl_file、
     *  pinned_certs の各要素のうち、誤りのないパスを 1 件ずつ渡します。\n
     *  本関数が POTR_OK を返し、roles に POTR_CONFIG_ROLE_ALL を指定した設定は、
     *  potr_service_open_from_config() でも設定の誤りになりません
     *  (名前解決、ソケット、および認証ファイルの存在・読み取り・内容の検査を除きます)。\n
     *  誤りの内容には、設定の値 (鍵とパスフレーズを含みます) を含めません。\n
     *  本関数はトレースへ誤りを出力しません。\n
     *  設定ファイルのパスから potr_trace_config_path_derive() と同じ規則で導いた場所にトレース専用ファイルがある場合は、
     *  設定ファイルの検証の結果によらず、その内容も検証し、誤りを同じように報告します。
     *  どちらのファイルの誤りかは、potr_config_issue::file_path で区別できます。\n
     *  トレース専用ファイルがない場合は、正常として扱います。ある場合に読み取れないときは、ほかの誤りの有無によらず
     *  POTR_ERR_IO を返します (メモリ不足を除きます)。
     *
     *  @par            使用例
        @code{.c}
        static void on_issue(const potr_config_issue *issue, void *user_data)
        {
            (void)user_data;
            fprintf(stderr, "%s: %s\n", issue->key_path, issue->message);
        }

        potr_config_validate_options options = {0};
        size_t count = 0;
        options.roles = POTR_CONFIG_ROLE_ALL;
        options.on_issue = on_issue;
        int ret = potr_config_validate_file("porter-services.jsonc", &options, &count);
        if (ret == POTR_ERR_INVALID_CONFIG) {
            // 設定の誤りが count 件ある
        } else if (ret != POTR_OK) {
            // 読み取りの失敗、メモリ不足、引数の誤り
        }
        @endcode
     *
     *  @par            スレッド セーフ
     *  本関数は条件付きスレッド セーフです。\n
     *  JSONC の解析はスレッドごとに独立した状態を使うため、ほかの解析と並行に実行できます。
     *  ほかの解析には、設定の読み込み・検証・列挙の解析と、同じプロセスで cJSON を直接呼ぶ解析
     *  (struct_meta_json_file_load() を含みます) が含まれます。\n
     *  この並行実行は、libcjson_app が同梱の cJSON 本体へ独自のパッチ (0003) を当て、誤りの位置をスレッド ローカルにしていることに依存します。
     *  パッチ 0003 の適用はビルド時に検査されます。パッチを当てていない cJSON とリンクした場合は成り立ちません。\n
     *  ロード後に cJSON_InitHooks() を解除・再差し替えしないでください。\n
     *  入力、出力先、コールバックの user_data を共有する場合の同期は、利用側が行います。\n
     *  コールバックは、本関数を呼んだスレッドで、本関数の復帰の前に呼ばれます。\n
     *  コールバックから porter の関数を呼べます。1 回の本関数の呼び出しの中では、コールバックは同時には呼ばれません。別のスレッドが本関数を同時に呼んだ場合は、それぞれの呼び出しのコールバックが並行して呼ばれます。
     */
    POTR_EXPORT extern int POTR_API potr_config_validate_file(const char *config_path,
                                                              const potr_config_validate_options *options,
                                                              size_t *issue_count);

    /* potr-req: id=POTR-TRACE-FUNC-080; uuid=2c7a4068-7e8c-430b-abb5-08ce4d1456a5 */
    /**
     *  @brief          サービス設定ファイルのパスからトレース専用ファイルのパスを導出します。
     *  @param[in]      config_path サービス設定ファイルのパス (UTF-8、NUL 終端)。NULL を渡してはなりません。
     *  @param[out]     trace_path_out トレース専用ファイルのパスを格納するポインター。
     *                  成功時は確保した文字列を格納し、potr_trace_config_path_free() で解放します。
     *                  失敗時は、trace_path_out が NULL でなければ NULL を格納します。
     *  @retval         POTR_OK                   パスを導出しました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT config_path または trace_path_out が NULL、
     *                                            またはパスが OS の扱える長さを超えます。
     *  @retval         POTR_ERR_OUT_OF_MEMORY    メモリを確保できません。
     *
     *  サービス設定ファイルのパスの末尾から `.json` または `.jsonc` を大文字小文字を区別せずに
     *  取り除き、拡張子 `.trace.jsonc` を付加したパスを返します。\n
     *  この規則は、potr_service_open_from_config() がサービスを開く場合と同じです。
     *
     *  @par            使用例
        @code{.c}
        char *trace_path = NULL;
        if (potr_trace_config_path_derive("porter-services.jsonc", &trace_path) == POTR_OK) {
            // trace_path は "porter-services.trace.jsonc"
            potr_trace_config_path_free(trace_path);
        }
        @endcode
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    POTR_EXPORT extern int POTR_API potr_trace_config_path_derive(const char *config_path, char **trace_path_out);

    /**
     *  @brief          potr_trace_config_path_derive() が返した文字列を解放します。
     *  @param[in]      trace_path 解放する文字列。NULL の場合は何もしません。
     *
     *  文字列は libporter の中で確保するため、利用側の free() ではなく本関数で解放してください
     *  (Windows では、モジュールごとに C ランタイムのヒープが異なる構成があるためです)。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです (同じ文字列を同時に解放しない場合)。
     */
    POTR_EXPORT extern void POTR_API potr_trace_config_path_free(char *trace_path);

    /* potr-req: id=POTR-TRACE-FUNC-081; uuid=a4687b0c-8709-4bb5-a23e-e66086101e9d */
    /**
     *  @brief          トレース専用ファイルを検証し、誤りを報告します。
     *  @param[in]      trace_path トレース専用ファイルのパス (UTF-8)。
     *  @param[in]      options    検証の動作。NULL の場合はコールバックを呼びません。
     *                             roles、on_auth_file、on_service は使用しません (呼びません)。
     *  @param[out]     issue_count 見つけた誤りの件数を格納するポインター。NULL 可。
     *                              戻り値によらず、関数が復帰する時点までに報告した件数を格納します
     *                              (引数の誤りでは 0)。
     *  @retval         POTR_OK                    誤りはありません。
     *  @retval         POTR_ERR_INVALID_CONFIG    設定に誤りがあります (*issue_count は 1 以上)。
     *  @retval         POTR_ERR_INVALID_ARGUMENT  trace_path が NULL、options の roles に未定義のビット、
     *                                             または reserved が 0 でありません (*issue_count は 0)。
     *  @retval         POTR_ERR_IO                ファイルを開けない、または読み取りに失敗しました。
     *  @retval         POTR_ERR_OUT_OF_MEMORY     メモリを確保できません。それまでに報告した誤りは有効です。
     *
     *  トレース専用ファイルだけを、potr_config_validate_file() の専用ファイルの部分と同じ規則で
     *  検証し、誤りを見つけるたびに options->on_issue を呼びます。\n
     *  誤りには、サービスに属する場合 has_service_id と service_id を付けます。\n
     *  構文の誤りは 1 件だけ報告して検証を打ち切ります。読み取りの失敗とメモリ不足は、
     *  誤りを報告せずに打ち切ります。\n
     *  それ以外の誤りでは検証を続け、すべての誤りを報告します。
     *
     *  @note           options の roles は potr_config_validate_file() との互換のために受け付けますが、
     *                  トレース専用ファイルの検証には使用しません。on_auth_file と on_service も
     *                  トレース専用ファイルには該当しないため呼びません。
     *
     *  @par            使用例
        @code{.c}
        static void on_issue(const potr_config_issue *issue, void *user_data)
        {
            (void)user_data;
            fprintf(stderr, "%s: %s\n", issue->key_path, issue->message);
        }

        potr_config_validate_options options = {0};
        size_t count = 0;
        options.roles = POTR_CONFIG_ROLE_ALL;
        options.on_issue = on_issue;
        int ret = potr_trace_config_validate_file("porter-services.trace.jsonc", &options, &count);
        if (ret == POTR_ERR_INVALID_CONFIG) {
            // 設定の誤りが count 件ある
        }
        @endcode
     *
     *  @par            スレッド セーフ
     *  本関数は条件付きスレッド セーフです。\n
     *  JSONC の解析はスレッドごとに独立した状態を使うため、ほかの解析と並行に実行できます。
     *  ほかの解析には、設定の読み込み・検証・列挙の解析と、同じプロセスで cJSON を直接呼ぶ解析
     *  (struct_meta_json_file_load() を含みます) が含まれます。\n
     *  この並行実行は、libcjson_app が同梱の cJSON 本体へ独自のパッチ (0003) を当て、誤りの位置を
     *  スレッド ローカルにしていることに依存します。パッチ 0003 の適用はビルド時に検査されます。\n
     *  ロード後に cJSON_InitHooks() を解除・再差し替えしないでください。\n
     *  入力、出力先、コールバックの user_data を共有する場合の同期は、利用側が行います。
     */
    POTR_EXPORT extern int POTR_API potr_trace_config_validate_file(const char *trace_path,
                                                                    const potr_config_validate_options *options,
                                                                    size_t *issue_count);

    /* potr-req: id=POTR-CONFIG-FUNC-007; uuid=a1ee646d-15a7-466f-904e-d1c2d752f69f */
    /**
     *  @brief          設定ファイルに定義されたサービスの ID を列挙します。
     *  @param[in]      config_path 設定ファイルのパス (UTF-8)。
     *  @param[out]     ids         成功時に、ID の配列の先頭を格納するポインター。
     *                              配列は potr_config_service_ids_free() で解放します。
     *                              サービスが 0 件の場合は NULL を格納します。失敗時は NULL を格納します。
     *  @param[out]     count       成功時に ID の件数を格納するポインター。失敗時は 0 を格納します。
     *  @retval         POTR_OK                    列挙しました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT  config_path、ids、count のいずれかが NULL です。
     *  @retval         POTR_ERR_INVALID_CONFIG    構文の誤り、またはルートの構造の誤り
     *                                             (知らないルートのキー、正規でないサービスの ID、
     *                                             ルート直下または services 直下の重複したキー、global または services 自体の型の誤り) があります。
     *  @retval         POTR_ERR_IO                設定ファイルを開けない、または読み取りに失敗しました。
     *  @retval         POTR_ERR_OUT_OF_MEMORY     メモリを確保できません。
     *
     *  設定ファイルを読み、ルートの構造を検証して、services のキーを設定ファイルに書かれた順に返します。\n
     *  global の本文、サービス本文の型と項目は検証しません。本文を含めて検証する場合は potr_config_validate_file() を使います。\n
     *  誤りは ERROR のトレースへ出力します。
     *
     *  @par            スレッド セーフ
     *  本関数は条件付きスレッド セーフです。\n
     *  JSONC の解析はスレッドごとに独立した状態を使うため、ほかの解析と並行に実行できます。
     *  ほかの解析には、設定の読み込み・検証・列挙の解析と、同じプロセスで cJSON を直接呼ぶ解析
     *  (struct_meta_json_file_load() を含みます) が含まれます。\n
     *  この並行実行は、libcjson_app が同梱の cJSON 本体へ独自のパッチ (0003) を当て、誤りの位置をスレッド ローカルにしていることに依存します。
     *  パッチ 0003 の適用はビルド時に検査されます。パッチを当てていない cJSON とリンクした場合は成り立ちません。\n
     *  ロード後に cJSON_InitHooks() を解除・再差し替えしないでください。\n
     *  入力と出力先を共有する場合の同期は、利用側が行います。
     */
    POTR_EXPORT extern int POTR_API potr_config_list_service_ids(const char *config_path, int64_t **ids, size_t *count);

    /**
     *  @brief          potr_config_list_service_ids() が返した配列を解放します。
     *  @param[in]      ids 解放する配列。NULL の場合は何もしません。
     *
     *  配列は libporter の中で確保するため、利用側の free() ではなく本関数で解放してください
     *  (Windows では、モジュールごとに C ランタイムのヒープが異なる構成があるためです)。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです (同じ配列を同時に解放しない場合)。
     */
    POTR_EXPORT extern void POTR_API potr_config_service_ids_free(int64_t *ids);

    /**
     *  @brief          サービス定義の名簿と自局インターフェイスのアドレスから自局のメンバー ID を判定します。
     *  @param[in]      service       サービス定義構造体へのポインター。NULL を渡してはなりません。
     *  @param[out]     member_id_out 判定したメンバー ID の格納先。NULL を渡してはなりません。
     *  @retval         POTR_OK                   一意に自局のメンバー ID を特定しました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT service または member_id_out が NULL です。
     *  @retval         POTR_ERR_INVALID_CONFIG   名簿が不正、または複数のメンバーに一致しました。
     *  @retval         POTR_ERR_NOT_FOUND        自局のアドレスと一致するメンバーがありません。
     *  @retval         POTR_ERR_IO               自局アドレスの列挙に失敗しました。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    POTR_EXPORT extern int POTR_API potr_member_id_resolve(const potr_service_def *service, uint32_t *member_id_out);

    /**
     *  @brief          設定ファイルのサービス定義と自局インターフェイスのアドレスから自局のメンバー ID を判定します。
     *  @param[in]      config_path   設定ファイルのパス (UTF-8)。NULL を渡してはなりません。
     *  @param[in]      service_id    対象のサービス ID。
     *  @param[out]     member_id_out 判定したメンバー ID の格納先。NULL を渡してはなりません。
     *  @retval         POTR_OK                   一意に自局のメンバー ID を特定しました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT config_path または member_id_out が NULL です。
     *  @retval         POTR_ERR_INVALID_CONFIG   設定または名簿が不正、または複数のメンバーに一致しました。
     *  @retval         POTR_ERR_NOT_FOUND        指定サービスが存在しない、または一致するメンバーがありません。
     *  @retval         POTR_ERR_OUT_OF_MEMORY    メモリを確保できません。
     *  @retval         POTR_ERR_IO               設定ファイルの読み取り、または自局アドレスの列挙に失敗しました。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    POTR_EXPORT extern int POTR_API potr_member_id_resolve_from_config(const char *config_path, int64_t service_id,
                                                                       uint32_t *member_id_out);

    /**
     *  @brief          固定メンバーの ID から対応する peer_id を検索します。
     *  @param[in]      handle      セッション ハンドル。
     *  @param[in]      member_id   固定メンバーの ID (1〜UINT32_MAX)。
     *  @param[out]     peer_id_out 検索結果の格納先。NULL を渡してはなりません。
     *  @retval         POTR_OK                   peer_id を取得しました。
     *  @retval         POTR_ERR_INVALID_HANDLE   ハンドルが未登録または終了済みです。
     *  @retval         POTR_ERR_INVALID_ARGUMENT 引数が不正、または範囲メンバーの ID を指定しました。
     *  @retval         POTR_ERR_NOT_FOUND        自局の ID を指定した、または対象が存在しません。
     *  @retval         POTR_ERR_UNSUPPORTED      GROUP 以外の種別で呼び出しました。
     *  @return         サービスを継続できない場合は、その原因のコード (potr_service_send() と同じ) を返します。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    POTR_EXPORT extern int POTR_API potr_peer_find_by_member(potr_context *handle, uint32_t member_id,
                                                             potr_peer_id *peer_id_out);

    /**
     *  @brief          端局の IPv4 アドレスから対応する peer_id を検索します。
     *  @param[in]      handle      セッション ハンドル。
     *  @param[in]      address     検索する端局の IPv4 アドレス文字列。NULL を渡してはなりません。
     *  @param[out]     peer_id_out 検索結果の格納先。NULL を渡してはなりません。
     *  @retval         POTR_OK                   peer_id を取得しました。
     *  @retval         POTR_ERR_INVALID_HANDLE   ハンドルが未登録または終了済みです。
     *  @retval         POTR_ERR_INVALID_ARGUMENT 引数が不正、または複数のピアに一致しました。
     *  @retval         POTR_ERR_NOT_FOUND        一致する認識済みピアが存在しません。
     *  @retval         POTR_ERR_UNSUPPORTED      GROUP 以外の種別で呼び出しました。
     *  @return         サービスを継続できない場合は、その原因のコード (potr_service_send() と同じ) を返します。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    POTR_EXPORT extern int POTR_API potr_peer_find_by_address(potr_context *handle, const char *address,
                                                              potr_peer_id *peer_id_out);

    /**
     *  @brief          peer_id からメンバー ID と判明している経路別アドレスを取得します。
     *  @param[in]      handle   セッション ハンドル。
     *  @param[in]      peer_id  検索するピア識別子。
     *  @param[out]     info_out 検索結果の格納先。NULL を渡してはなりません。
     *  @retval         POTR_OK                   ピア情報を取得しました。
     *  @retval         POTR_ERR_INVALID_HANDLE   ハンドルが未登録または終了済みです。
     *  @retval         POTR_ERR_INVALID_ARGUMENT 引数が不正、または予約値を指定しました。
     *  @retval         POTR_ERR_NOT_FOUND        対象のピアが存在しません。
     *  @retval         POTR_ERR_UNSUPPORTED      GROUP 以外の種別で呼び出しました。
     *  @return         サービスを継続できない場合は、その原因のコード (potr_service_send() と同じ) を返します。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    POTR_EXPORT extern int POTR_API potr_peer_get_info(potr_context *handle, potr_peer_id peer_id,
                                                       potr_peer_info *info_out);

    /**
     *  @brief          選んだ範囲の通信を、サービスを開いたまま閉塞します。
     *  @param[in]      handle     セッション ハンドル。
     *  @param[in]      peer       閉塞する相手。すべての相手の場合は POTR_BLOCK_ALL_PEERS を指定します。
     *  @param[in]      path_index 閉塞する自局の経路番号 (0 から)。すべての経路の場合は POTR_BLOCK_ALL_PATHS を指定します。
     *  @retval         POTR_OK                   閉塞しました。すでに同じ単位で閉塞している場合も含みます。
     *  @retval         POTR_ERR_NOT_FOUND        名簿にないメンバー ID、または自局を指定しました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT handle が NULL、経路番号が範囲外、アドレスの形式の誤り、
     *                                            名簿の範囲外のアドレス、または固定の相手へのアドレスの指定です。
     *  @retval         POTR_ERR_UNSUPPORTED      種別が対応していない単位です。
     *  @retval         POTR_ERR_OUT_OF_MEMORY    記録を確保できません。
     *  @retval         POTR_ERR_IO               GROUP で、時刻を取得できません。何も閉塞していません。
     *  @retval         POTR_ERR_INVALID_HANDLE   ハンドルが未登録または終了済みです。
     *  @retval         POTR_ERR_CANCELED         正常終了の処理中のため受け付けません。
     *  @return         サービスを継続できない場合は、その原因のコード (potr_service_send() と同じ) を返します。
     *
     *  相手 (@p peer) と経路 (@p path_index) の組み合わせで、次の 4 つの単位を指定します。
     *
     *  Table: 引数と閉塞の単位
     *
     *  | peer                   | path_index             | 単位                       |
     *  | ---------------------- | ---------------------- | -------------------------- |
     *  | `POTR_BLOCK_ALL_PEERS` | `POTR_BLOCK_ALL_PATHS` | サービス全体               |
     *  | `POTR_BLOCK_ALL_PEERS` | 番号                   | 経路                       |
     *  | 相手                   | `POTR_BLOCK_ALL_PATHS` | 相手                       |
     *  | 相手                   | 番号                   | 特定の相手の特定の経路     |
     *
     *  `POTR_TYPE_UNICAST_RAW_GROUP` では 4 つの単位を、片方向の種別ではサービス全体と経路を使えます。
     *  `POTR_TYPE_UNICAST_BIDIR`、`POTR_TYPE_UNICAST_BIDIR_N1`、`POTR_TYPE_TCP_BIDIR` では使えません。\n
     *  4 つの単位の記録は互いに独立しており、当てはまる記録が 1 つでもあれば通信を止めます。\n
     *  閉塞は、解除するか、サービスを閉じるまで続きます。\n
     *  接続中の相手の全経路が止まる場合は、FIN を OS に渡してから戻ります。相手の応答は待ちません。
     *  送信を待っていたデータは破棄し、待機中の送信は POTR_ERR_BLOCKED を返します。
     *
     *  @par            スレッド セーフ
     *  本関数は条件付きスレッド セーフです。\n
     *  同一 @p handle に対して、複数のスレッドから同時に呼び出せます。コールバック内からも呼び出せます。\n
     *  potr_service_close() と同時に呼び出せます。受付停止後は POTR_ERR_CANCELED を返します。
     */
    POTR_EXPORT extern int POTR_API potr_service_block(potr_context *handle, const potr_block_peer *peer,
                                                       size_t path_index);

    /**
     *  @brief          閉塞を解除します。
     *  @param[in]      handle     セッション ハンドル。
     *  @param[in]      peer       解除する相手。すべての相手の場合は POTR_BLOCK_ALL_PEERS を指定します。
     *  @param[in]      path_index 解除する自局の経路番号 (0 から)。すべての経路の場合は POTR_BLOCK_ALL_PATHS を指定します。
     *  @retval         POTR_OK                   解除しました。
     *  @retval         POTR_ERR_NOT_FOUND        名簿にないメンバー ID か自局を指定したか、同じ単位の閉塞がありません。
     *  @retval         POTR_ERR_INVALID_ARGUMENT potr_service_block() と同じ条件です。
     *  @retval         POTR_ERR_UNSUPPORTED      種別が対応していない単位です。
     *  @retval         POTR_ERR_INVALID_HANDLE   ハンドルが未登録または終了済みです。
     *  @retval         POTR_ERR_CANCELED         正常終了の処理中のため受け付けません。
     *  @return         サービスを継続できない場合は、その原因のコード (potr_service_send() と同じ) を返します。
     *
     *  閉塞したときと同じ単位の記録だけを消します。ほかの単位の記録は残ります。\n
     *  範囲の端局は、その端局のどの経路のアドレスでも指定できます。\n
     *  相手に接続は求めません。通信は、解除の後の定期の PING や鍵の確立の再試行で再開します。
     *  すぐに再開する場合は potr_peer_connect() を呼び出します。
     *
     *  @par            スレッド セーフ
     *  本関数は条件付きスレッド セーフです。\n
     *  同一 @p handle に対して、複数のスレッドから同時に呼び出せます。コールバック内からも呼び出せます。\n
     *  potr_service_close() と同時に呼び出せます。受付停止後は POTR_ERR_CANCELED を返します。
     */
    POTR_EXPORT extern int POTR_API potr_service_unblock(potr_context *handle, const potr_block_peer *peer,
                                                         size_t path_index);

    /**
     *  @brief          閉塞の一覧を取得します。
     *  @param[in]      handle   セッション ハンドル。
     *  @param[out]     items    一覧の格納先。capacity が 0 の場合は NULL を指定できます。
     *  @param[in]      capacity items の要素数。
     *  @param[out]     total    全件数の格納先。NULL を渡してはなりません。
     *  @retval         POTR_OK                   一覧を取得しました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT handle または total が NULL、または capacity が 0 でないのに items が NULL です。
     *  @retval         POTR_ERR_UNSUPPORTED      閉塞に対応していない種別です。
     *  @retval         POTR_ERR_INVALID_HANDLE   ハンドルが未登録または終了済みです。
     *  @retval         POTR_ERR_CANCELED         正常終了の処理中のため受け付けません。
     *  @return         サービスを継続できない場合は、その原因のコード (potr_service_send() と同じ) を返します。
     *
     *  全件数を @p total に、閉塞した順に先頭から @p capacity 件までを @p items に格納します。
     *
     *  @par            スレッド セーフ
     *  本関数は条件付きスレッド セーフです。\n
     *  同一 @p handle に対して、複数のスレッドから同時に呼び出せます。コールバック内からも呼び出せます。\n
     *  potr_service_close() と同時に呼び出せます。受付停止後は POTR_ERR_CANCELED を返します。
     */
    POTR_EXPORT extern int POTR_API potr_service_get_blocks(potr_context *handle, potr_block_info *items,
                                                            size_t capacity, size_t *total);

    /**
     *  @brief          定期の PING や再試行の時刻を待たずに、相手との接続を始めます (GROUP 専用)。
     *  @param[in]      handle セッション ハンドル。
     *  @param[in]      peer   接続する相手。範囲の端局では、アドレスで 1 局を指定します。NULL を渡してはなりません。
     *  @retval         POTR_OK                   接続を始めたか、相手の再試行を待っているか、すでに接続しています。
     *  @retval         POTR_ERR_BLOCKED          サービス全体、相手、または相手の全経路を閉塞しています。
     *  @retval         POTR_ERR_NOT_FOUND        名簿にないメンバー ID、または自局を指定しました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT handle または peer が NULL、範囲のメンバーでアドレスを省いた、
     *                                            またはアドレスの指定に誤りがあります。
     *  @retval         POTR_ERR_UNSUPPORTED      GROUP 以外の種別で呼び出しました。
     *  @retval         POTR_ERR_INVALID_HANDLE   ハンドルが未登録または終了済みです。
     *  @retval         POTR_ERR_CANCELED         正常終了の処理中のため受け付けません。
     *  @retval         POTR_ERR_OUT_OF_MEMORY    認識していない範囲の端局へ PING を送る領域を確保できません。
     *  @retval         POTR_ERR_IO               時刻を取得できません。
     *  @return         サービスを継続できない場合は、その原因のコード (potr_service_send() と同じ) を返します。
     *
     *  接続の成立を待たずに戻ります。接続の成立は POTR_EVENT_CONNECTED で通知します。\n
     *  事前共有鍵方式と暗号化なしでは、閉塞していないすべての経路で PING を送ります。\n
     *  証明書方式では、自局が鍵の確立を始める側の場合に、再試行の時刻を待たずに鍵の確立を始めます。
     *  始めた鍵の確立に相手の応答がまだない場合は、最初のパケットを送り直します。
     *  相手が始める側の場合は、相手の次の再試行を待ちます。
     *
     *  @par            スレッド セーフ
     *  本関数は条件付きスレッド セーフです。\n
     *  同一 @p handle に対して、複数のスレッドから同時に呼び出せます。コールバック内からも呼び出せます。\n
     *  potr_service_close() と同時に呼び出せます。受付停止後は POTR_ERR_CANCELED を返します。
     */
    POTR_EXPORT extern int POTR_API potr_peer_connect(potr_context *handle, const potr_block_peer *peer);

#ifdef __cplusplus
}
#endif /* __cplusplus */

/** @} */

#endif /* PORTER_SPEC_H */
