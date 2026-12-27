# porter

porter は UDP/IP および TCP/IP に対応するクロスプラットフォーム (Linux / Windows) 通信ライブラリです。  
1:1・1:N・N:1 の UDP 通信と、1:1 の TCP 接続型通信 (片方向および双方向) を備え、再送制御、ヘルス チェック、データ圧縮、マルチパス、暗号化・認証を提供します。  
独自の通信形式を用いるため、通信する双方が porter を使用することを前提とします。

> [!NOTE]
> このリポジトリは他のサブモジュールと組み合わせて利用することを想定しています。  
> [c-modernization-kit](https://github.com/Hondarer/c-modernization-kit) に統合された利用例があります。  
> `c-modernization-kit` リポジトリ内の `app/porter` サブモジュールの統合例を参照してください。

## 目的別の入口

- [機能仕様](functional-spec/README.md)
- [API ガイド](api.md)
- [構成ファイル仕様](config.md)
- [サイジングと設計パラメーター](sizing.md)
- [アーキテクチャーと責務](architecture.md)
- [通信シーケンス](sequence.md)
- [実装の保守と未解決事項](maintenance.md)
- [通信記録のファイル形式と解析の手順](trace-file-format.md)
- [Windows と WSL の相互接続試験](interop-test.md)
- [porter の性能測定](performance-measurement.md)
- [porter コーディング規範](coding-guideline.md)
- [porter 機能仕様の記載規範](functional-spec-guideline.md)

## 特徴

Table: porter の主要機能一覧

| 機能 | 詳細 |
|---|---|
| トランスポート | UDP/IPv4、TCP/IPv4 |
| 通信モデル | UDP: ユニキャスト (`unicast` / `unicast_bidir` / `unicast_bidir_n1` / `unicast_raw_group`)、マルチキャスト、ブロードキャスト<br>TCP: 1:1 接続型通信 (`tcp` / `tcp_bidir`) |
| 通信モード | **通常モード**: NACK ベース再送制御・スライディング ウィンドウ (最大 256 スロット) <br>**RAW モード** (`*_raw`): 再送なし・ベスト エフォート。届かない通番だけを飛ばし、欠落の位置で DISCONNECTED と CONNECTED を発行 |
| リオーダー吸収 | `reorder_timeout` でギャップ検出後の待機時間を設定 (省略時は RAW モードが 10 ミリ秒、ほかは 0)。待機中に追い越しパケットが到着すれば NACK / DISCONNECTED を発行しない (通常・RAW モード共通)。マルチキャスト/ブロードキャスト通常モードでは NACK 送出タイミングを 100%〜200% の範囲で自動ジッタ分散し NACK implosion を抑制 |
| データ圧縮 | raw DEFLATE (両 OS 共通の app/zlib) |
| フラグメント化 | 最大 65,535 バイトのメッセージを自動分割・結合 |
| ヘルス チェック | 片方向 type 1-6 は `health_interval` ごとに PING を送信し (RAW の 3 種は DATA の送信中は送信しません)、有効な PING / DATA 受信で疎通を維持します。双方向 UDP (`unicast_bidir` / `unicast_bidir_n1`) は定周期 PING の送受信で接続を確立するため、実効 `health_interval` が 0 のままでは `CONNECTED` 状態へ遷移しません。各パスの PING 受信状態変化時には割り込み PING も送信します。 |
| マルチパス | 最大 8 経路および最大 4 つの優先グループによる送信先の切り替え |
| 暗号化・認証 | AES-256-GCM によるデータ保護とリプレイ対策。事前共有鍵 (`"psk"`) または X.509 証明書による相互認証 (`"cert"`、DTLS 1.2 / TLS 1.3) |
| 通信記録 (トレース) | 送受信したパケットと受信検証の結果を、サービスごとに pcapng 形式で記録。実行中に開始と停止が可能 |
| プラットフォーム | Linux、Windows 両プラットフォーム対応 |

### UDP と TCP の使い分け

UDP と TCP は、通過する網の性質と必要な到達範囲に応じて使い分けます。

Table: UDP と TCP の主な用途と特性

| 通信種別 | 適した網と用途 | 到達範囲 | 特徴と補足 |
|---|---|---|---|
| UDP | 同一テナント内の閉域網など、利用側が帯域と経路上の機器を管理できる網での複数機器連携 | 1:1、1:N、N:1 | 輻輳制御を行いません |
| TCP | 帯域を共有する回線や広域の回線を通過する、閉域網どうしの拠点間通信 | 1:1 のみ | 輻輳制御と経路に合わせた送出サイズ調整を TCP が担い、NAT やポート転送を通過しやすい性質があります。相手が複数の場合は相手ごとにサービスを定義します |

マルチパスは UDP と TCP のどちらでも利用でき、広域の回線を通過する場合は証明書方式の暗号化と認証が適しています。  
選択の基準と前提の詳細は、[通信種別 (transport) 機能仕様](functional-spec/transport.md) を参照してください。

## クイック スタート

### 構成ファイルの準備

porter は JSONC 形式の構成ファイルでサービスを定義します。詳細は [構成ファイル仕様](config.md) を参照してください。

```jsonc
// 共通設定とユニキャスト サービスの例
{
  "global": {
    "window_size": 16,
    "udp_health_interval": "3000ms",
    "udp_health_timeout": "10000ms",
  },
  "services": {
    "1001": {
      "type": "unicast",
      "src_addr1": "192.168.1.20",
      "dst_addr1": "192.168.1.10",
      "dst_port": 5001,
    }
  }
}
```

### 受信者の実装例

```c
#include "porter.h"

static void on_event(int64_t service_id, potr_peer_id peer_id,
                     potr_event event, const void *data, size_t size) {
    (void)service_id;
    (void)peer_id;
    (void)data;
    (void)size;
    switch (event) {
    case POTR_EVENT_CONNECTED:
        /* 片方向は最初の有効 PING / DATA、双方向は PING ハンドシェイク成立 */
        break;
    case POTR_EVENT_DISCONNECTED:
        /* タイムアウト / FIN / REJECT 受信 / RAW モードの届かない通番 (続けて CONNECTED を通知) */
        break;
    case POTR_EVENT_DATA:
        /* データ受信: data[0..size-1] に内容 */
        break;
    case POTR_EVENT_PATH_CONNECTED:
    case POTR_EVENT_PATH_DISCONNECTED:
        /* 経路単位の状態変化。引数の意味は API ガイドを参照 */
        break;
    }
}

int main(void) {
    potr_context *handle = NULL;
    if (potr_service_open_from_config("porter-services.jsonc", 1001,
                                     POTR_ROLE_RECEIVER, 0U, NULL, 0U, NULL, 0U,
                                     on_event, &handle) != POTR_OK) {
        return 1;
    }
    /* 実際のアプリケーションでは、ここで終了要求を待機します。 */
    potr_service_close(handle);
    return 0;
}
```

### 送信者の実装例

```c
#include "porter.h"
#include <string.h>

int main(void) {
    potr_context *handle = NULL;
    const char *msg = "Hello, porter!";
    int ret;
    if (potr_service_open_from_config("porter-services.jsonc", 1001,
                                     POTR_ROLE_SENDER, 0U, NULL, 0U, NULL, 0U,
                                     NULL, &handle) != POTR_OK) {
        return 1;
    }

    ret = potr_service_send(handle, POTR_PEER_NA, msg, strlen(msg), POTR_SEND_BLOCKING, NULL);

    potr_service_close(handle);
    if (ret != POTR_OK) {
        return 1;
    }
    return 0;
}
```

### テスト

```sh
# 構成ファイルの事前確認
prod/cbin/porter-config-check prod/sample-config/porter-services.jsonc

# 受信側 (別ターミナルで先に起動)
prod/cbin/porter-test receiver prod/sample-config/porter-services.jsonc 1001

# 送信側
prod/cbin/porter-test sender prod/sample-config/porter-services.jsonc 1001
```

## API 仕様書

<!-- docsfw の仕上がりパスに対する相対リンク。この Markdown からの相対パスではないことに注意 -->

生成前またはリンク先を参照できない場合は、[Doxygen の生成入口](../prod/README.md) と [doxyfw の生成手順](../../../framework/doxyfw/docs/makefile-usage.md) を参照してください。

- [porter (public) の Doxygen](../../../doxygen/porter_public/index.html)
- [porter (public) の単一ファイル版](doxybook2_public/README.md)

## モジュール仕様書

<!-- docsfw の仕上がりパスに対する相対リンク。この Markdown からの相対パスではないことに注意 -->

- [porter (internal) の Doxygen](../../../doxygen/porter_internal/index.html)
- [porter (internal) の単一ファイル版](doxybook2_internal/README.md)

## 文書一覧

\toc depth=-1 exclude-basedir=true exclude="doxybook2_public/*" exclude="doxybook2_internal/*"
