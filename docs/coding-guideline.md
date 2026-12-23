# porter コーディング規範 (特化事項)

## 概要

本書は、上位の [共通コーディング規範](../../general/docs/coding-guideline.md) の一般則に対して、porter を利用するコードおよび porter 自身に適用する特化事項をまとめます。

章立ては上位文書の章に対応させ、porter 固有の追記・上書き事項のみを記載します。

porter 固有の規則、制限、遵守事項は、今後もすべて本書に集約します。

## 命名規則の特化事項

### 基本方針

porter のライブラリ接頭辞は `potr_` です。  
公開の関数・型は `potr_`、ライブラリ内共有 (`include_internal/`) の関数・型は `potr_internal_` を前置きします。  
ライブラリ内共有の外部リンケージ変数は `g_potr_internal_`、公開共有変数は `g_potr_` を前置きします (公開共有変数は必要最低限に厳選)。  
`static` 関数にはライブラリ接頭辞を付けず、ファイル内共有変数は `s_` を前置きします。

すべての識別子を snake_case とします。  
PascalCase (`PotrContext` など) と camelCase (`potrOpenService` など) は使用しません。

ソース ファイルとヘッダー ファイルの名前も snake_case とします。  
ヘッダー ファイル名の `_internal` は、同名の公開ヘッダーがあるときだけ付けます (上位規範と同じ)。

公開 API は `potr_<カテゴリ名詞>_<動詞または属性>` の順序を正とします。  
ライブラリ内共有 API は `potr_internal_<カテゴリ名詞>_<動詞または属性>` とします。

### 記法統一の経緯

porter は当初、公開 API を camelCase、型を PascalCase、内部関数を snake_case という混成の記法で実装していました。  
記法の違いが事実上の公開・内部の判別手段として機能していましたが、記法を混在させる運用をやめ、リポジトリ内のほかのライブラリと同様に snake_case へ統一しました。

上位規範は、スコープ判定をヘッダー配置で行ったうえで、ライブラリ内共有の関数・型に `<lib>_internal_`、外部リンケージ変数に `g_<lib>_internal_` を付けると定めています。  
porter もこの規則に従い、`include_internal/` で宣言する関数・型は `potr_internal_`、外部リンケージ変数は `g_potr_internal_` とします。

命名規則に反する既存の API も改名し、旧名の別名 (alias) は提供しません。

### 公開関数の改名対応

Table: 公開関数の旧名新名対応表

| 旧名 | 新名 |
|---|---|
| `potrOpenService` | `potr_service_open` |
| `potrOpenServiceFromConfig` | `potr_service_open_from_config` |
| `potrCloseService` | `potr_service_close` |
| `potrGetServiceType` | `potr_service_get_type` |
| `potrGetTracer` | `potr_tracer_get` |
| `potrSend` | `potr_service_send` |
| `potrDisconnectPeer` | `potr_peer_disconnect` |

`potr_service_send` はサービス ハンドルを使ってデータを送信する API です。

### 公開型の改名対応

Table: 公開型の旧名新名対応表

| 旧名 | 新名 | 種別 |
|---|---|---|
| `PotrType` | `potr_type` | enum |
| `PotrRole` | `potr_role` | enum |
| `PotrEvent` | `potr_event` | enum |
| `PotrServiceDef` | `potr_service_def` | struct |
| `PotrGlobalConfig` | `potr_global_config` | struct |
| `PotrPacket` | `potr_packet` | struct |
| `PotrContext` | `potr_context` | struct (不透明型) |
| `PotrPeerId` | `potr_peer_id` | 整数型の alias |
| `PotrRecvCallback` | `potr_recv_fn` | 関数ポインター |

### 内部型の改名対応

Table: 内部型の旧名新名対応表

| 旧名 | 新名 | 種別 |
|---|---|---|
| `PotrPayloadElem` | `potr_internal_payload_elem` | struct |
| `PotrSendQueue` | `potr_internal_send_queue` | struct |
| `PotrNackDedupEntry` | `potr_internal_nack_dedup_entry` | struct |
| `PotrPeerContext` | `potr_internal_peer_context` | struct |
| `PotrPathThreadArg` | `potr_internal_path_thread_arg` | struct |
| `PotrPreparedPathEvents` | `potr_internal_prepared_path_events` | struct |
| `PotrPacketSessionHdr` | `potr_internal_packet_session_hdr` | struct |
| `PotrWindow` | `potr_internal_window` | struct |
| `PotrConnectedThreadsOps` | `potr_internal_connected_threads_ops` | struct |

> [!NOTE]
> `PotrSocket`、`potr_socket_cause_t` はこの表から除外しています。
> 通信のプラットフォーム抽象化層を cplat の net カテゴリへ移行したことで、ソケット型とソケット エラー要因の型は porter から cplat (`cplat_socket`、`cplat_error_cause`) へ移りました。
> porter 独自のソケット型 alias は存在しません。

### 内部共有関数・型・変数の接頭辞

`include_internal/` で宣言する関数と型には、上位規範に従い `potr_internal_` を必須とします。  
外部リンケージ変数には `g_potr_internal_` を必須とします。

```c
/* 公開 */
int potr_service_open(...);

/* ライブラリ内共有 (関数) */
int potr_internal_packet_parse(...);

/* ライブラリ内共有 (変数) */
extern int g_potr_internal_peer_count;
```

以前は接頭辞のなかった `config_*`、`packet_*`、`window_*`、`peer_*`、`seqnum_in_window`、`comm_recv_thread_*`、`tcp_recv_thread_*` の各関数へ `potr_` を付与していました。  
現行のライブラリ内共有関数は `potr_internal_` を前置きします。

> [!NOTE]
> `parse_ipv4_addr`、`resolve_ipv4_addr` は、当時この一覧に含まれていましたが、通信のプラットフォーム抽象化層を cplat の net カテゴリへ移行したことで porter から削除されました。
> 現行のアドレス解決は `cplat_ipv4_parse()` / `cplat_ipv4_resolve()` を使用します。

## エラー処理と戻り値規約

porter の公開 API および内部関数が戻り値として使用する共通結果コードの運用を示します。

### 定義ヘッダー

共通結果コードは `prod/include/porter/porter_result.h` に定義します。  
結果コードを使う公開ヘッダー、内部ヘッダー、実装、およびテストは、`porter_const.h` を経由せずに `porter_result.h` を直接インクルードします。  
`porter_result.h` が正であり、本節のコード一覧は参照用の写しです。

Table: porter 共通結果コード一覧

| カテゴリ | コード | 値 | 意味 |
|---|---|---:|---|
| 成功・その他 | `POTR_OK` | 0 | 成功 |
| 成功・その他 | `POTR_ERR_UNKNOWN` | -1 | 分類済みコードに該当しない内部障害 |
| 契約・探索 | `POTR_ERR_INVALID_ARGUMENT` | -2 | 引数が不正 |
| 契約・探索 | `POTR_ERR_UNSUPPORTED` | -3 | 現在の通信種別または状態では操作が未対応 |
| 契約・探索 | `POTR_ERR_NOT_FOUND` | -4 | 対象エントリが存在しない |
| 契約・探索 | `POTR_ERR_INVALID_HANDLE` | -5 | 未登録または終了済みのハンドル |
| 契約・探索 | `POTR_ERR_INVALID_CONFIG` | -6 | 設定ファイルの内容または設定構造体の値に誤りがある |
| 資源・状態 | `POTR_ERR_OUT_OF_MEMORY` | -10 | メモリ確保不可 |
| 資源・状態 | `POTR_ERR_FULL` | -11 | キューまたはウィンドウが満杯。`potr_service_send()` は、待ち合わせを指定しない送信で送信キューに空きがない場合に返す |
| 資源・状態 | `POTR_ERR_EMPTY` | -12 | キューが空、または順序整列済みパケットが未着 |
| 資源・状態 | `POTR_ERR_OUT_OF_WINDOW` | -13 | 受信ウィンドウの範囲外 |
| 通信・I/O | `POTR_ERR_DISCONNECTED` | -20 | 論理 CONNECTED 前または切断中 |
| 通信・I/O | `POTR_ERR_TIMEOUT` | -21 | タイムアウト |
| 通信・I/O | `POTR_ERR_EOF` | -22 | 終端到達、または TCP 切断 |
| 通信・I/O | `POTR_ERR_IO` | -23 | ファイルまたはネットワークの I/O 失敗 |
| 通信・I/O | `POTR_ERR_PROTOCOL` | -24 | 受信データがプロトコル要件不適合 |
| 制御 | `POTR_ERR_CANCELED` | -40 | シャットダウンによる待機または処理の中断 |

数値範囲は用途を識別しやすくするための区分であり、範囲だけを使った判定規約ではありません。  
コード値を変更または追加する場合は、公開 API、内部処理、テスト、および porter 利用側の全箇所への影響を調査します。

### 判定慣用句

呼び出し側の成否判定は、コード名との比較を正とします。

```c
int ret = potr_service_send(ctx, peer_id, data, size, 0, NULL);
if (ret != POTR_OK)
{
    return ret;
}
```

結果コードを受ける変数名は、上位規範に従い新規コードでは `ret` を第一選択とします。  
全エラーが負値のため `ret < 0` も等価ですが、名前比較を推奨します。  
特定のエラーを区別する場合は、`ret == POTR_ERR_DISCONNECTED` のようにコード名で比較します。  
`-1` などの数値リテラルとの比較は行いません。

### cplat 呼び出し結果の扱い

cplat の API を呼び出した結果は `ret != CPLAT_OK` の名前比較で判定します。  
porter の関数から返す場合は、`CPLAT_ERR_*` を porter の結果コードへ変換して返します。cplat の結果コードをそのまま porter の戻り値として直接返却しません。  
タイムアウトは `POTR_ERR_TIMEOUT`、ファイルおよびネットワークの失敗は `POTR_ERR_IO` のように、原因が判別できる場合は対応する分類へ変換します。  
受信復号では、認証タグ不一致 (`CPLAT_ERR_AUTHENTICATION_FAILED`) を `POTR_ERR_PROTOCOL`、メモリ不足を `POTR_ERR_OUT_OF_MEMORY`、その他の内部処理の失敗を `POTR_ERR_UNKNOWN` へ変換します。  
暗号文の長さなど、復号前に確認できる受信形式の不正も `POTR_ERR_PROTOCOL` とします。  
ローカルの引数・容量・範囲の不整合は `POTR_ERR_INVALID_ARGUMENT` へ変換し、受信パケットの認証不一致と区別します。設定ファイルの内容や設定構造体の値の誤りは `POTR_ERR_INVALID_CONFIG` へ変換し、API 引数の誤りと区別します。  
他の分類へ変換できない内部失敗は `POTR_ERR_UNKNOWN` とし、ソース コメントで判断の根拠を示します。  
ソケット API (`cplat/net`) の失敗は `cplat_error *detail_out` で受け取り、対応する `POTR_ERR_*` へ変換します。  
OS 固有コードは直接比較せず、`cplat_error_is()` と `CPLAT_CAUSE_*` を使用します。

```c
int ret = cplat_crypto_decrypt(...);
if (ret != CPLAT_OK)
{
    if (ret == CPLAT_ERR_AUTHENTICATION_FAILED)
    {
        return POTR_ERR_PROTOCOL;
    }
    if (ret == CPLAT_ERR_OUT_OF_MEMORY)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }
    if (ret == CPLAT_ERR_INVALID_ARGUMENT || ret == CPLAT_ERR_BUFFER_TOO_SMALL || ret == CPLAT_ERR_OUT_OF_RANGE)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }
    return POTR_ERR_UNKNOWN;
}
```

### 適用対象外

以下の関数群は、設計意図により共通結果コードの適用対象外とします。  
対象外の関数には、対象外である理由をコメントとして該当宣言に残します ([コーディング規範](../../general/docs/coding-guideline.md) の「一括変更で対象外とした箇所の明示」に従う)。

Table: 共通結果コード適用対象外の関数と理由

| 対象外の関数群 | 現行規約 | 理由 |
|---|---|---|
| 0/1 述語 (`potr_internal_seqnum_in_window`、`potr_internal_window_send_full`、`potr_internal_window_recv_needs_nack`、`potr_context.h` の inline 述語) | 真 1 / 偽 0 | 失敗モードのない純関数であり、成否の概念が適用されない |
| 3 状態以上の判定結果を返す比較・分類関数 | 判定結果そのもの | 成否ではなく状態の分類を返す |
| 値をそのまま返す関数 (`potr_internal_packet_wire_size`、`raw_base_type` などの getter) | 値そのもの | 結果コードの概念が適用されない |
| ハンドル・ポインター返却系 (`potr_tracer_get`、`potr_internal_peer_create`、`potr_internal_peer_find_by_*` など) | 成功時ポインター / 失敗・不在時 NULL | ポインター返却 API の慣用 |
| 戻り値を持たない関数 | `void` | 同上 |

> [!NOTE]
> ソケットに対する直接委譲ラッパー (`potr_sendto`、`potr_recvfrom`、`potr_poll_readable`、`potr_poll_writable`) と合成ラッパー (`potr_socket_open`、`potr_bind`、`potr_listen`、`potr_accept`、`potr_connect`、`potr_setsockopt`、`potr_socket_get_pending_error`) は、この表から除外しています。
> 通信のプラットフォーム抽象化層を cplat の net カテゴリへ移行したことで、porter はこれらの porter 独自ラッパーを持たず、`cplat_socket_sendto()` などの cplat API を直接呼び出します。
> cplat API の戻り値の扱いは、上記「cplat 呼び出し結果の扱い」に従います。

### スレッドの停止関数

スレッドを停止して終了を待つ内部関数 (`potr_internal_*_stop()`) は、戻り値を持たない `void` の関数とします。  
`cplat_thread_join()` は失敗を返さないため、停止関数が戻った時点でスレッドは終了しています。  
呼び出し元は停止の成否を確認せず、停止の後にそのスレッドが使う資源を解放します。  
停止関数は、`NULL` のコンテキストと範囲外のパス番号を受けた場合は何もせずに戻ります。

### 検証

```bash
# 数値リテラル比較や正値エラー判定の残存確認
grep -rnE '(==|!=|>)[[:space:]]*-?1\b' prod/libsrc --include='*.c'

# 局所テスト
make -C app/porter test
```
