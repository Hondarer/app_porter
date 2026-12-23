# 設定ファイル仕様

## 概要

porter は JSONC 形式のテキスト ファイルでサービスを定義します。サンプル ファイルの拡張子には `.jsonc` を使用します。ファイル名による形式の制限はなく、`.json` のファイルも読み込めます。  
1 つの設定ファイルに定義できるサービス数に上限はありません (初期バッファー容量は 64 で、超過時は自動拡張されます)。

`potr_service_open_from_config()` 呼び出し時にファイルを読み込み、指定した `service_id` のエントリを使用します。  
以後はファイルを参照しないため、起動後にファイルを変更しても動作に影響はありません。  
`potr_service_open()` を直接呼び出す場合は設定ファイルを使用せず、`potr_global_config` / `potr_service_def` 構造体を直接渡します。

## ファイル形式

```jsonc
{
  // 全サービス共通の設定
  "global": {
    "window_size": 64,
  },
  "services": {
    // キーはサービス ID の十進文字列
    "1001": {
      "type": "unicast",
      "src_addr1": "127.0.0.1",
      "dst_addr1": "127.0.0.1",
      "dst_port": 5001,
    }
  }
}
```

`global` は共通設定、`services` はサービス ID を十進文字列のキーとするオブジェクトです。ID は符号付き 64 ビット整数の範囲で指定します。存在しない項目には既定値を適用します。構文または内容が不正なファイルは `POTR_ERR_INVALID_CONFIG`、開けないまたは読み取りに失敗したファイルは `POTR_ERR_IO` を返します。

### 読み取り・NUL 検査・位置と秘匿情報の消去

- **バイナリ モード読み取り**: 設定ファイルは `"rb"` で開き、Windows のテキスト モードで `0x1A` がファイル終端とみなされないようにします。`setvbuf(_IONBF)` で入力バッファリングを無効化し、`fread()` 後に `ferror()` を確認して読み取り途中の入出力失敗を `POTR_ERR_IO` として検出します。
- **NUL と文字列内 `\u0000` の拒否**: ファイル内の生の NUL バイト、およびコメントと `\\u0000` を除いた JSON 文字列中の `\u0000` エスケープは、解析前に最初の位置 (1 始まりの行と byte 単位の列) とともに構文エラー (`POTR_CONFIG_ISSUE_SYNTAX`) として拒否します。
- **構文誤りの位置**: `cjson_app_cJSON_ParseJSONCWithLengthOpts()` が報告する位置は、解析器が解析を止めた byte オフセットを行 (1 始まり) と列 (1 始まり、byte 単位) へ変換したものです。入れ子の構文の誤りでは「解析を止めた位置」であり、不正な字句の先頭とは限りません (例えば `{,}` では `,` ではなく終端の `}` を指す場合があります)。閉じていないブロック コメントはそのコメントの開始位置を指します。
- **キー パスの形式**: 誤りや認証ファイルの参照で報告する `key_path` は RFC 6901 の JSON Pointer 形式です (`~` を `~0`、`/` を `~1` にエスケープ)。ルートの誤りは空文字列 `""` です。
- **所有領域の消去**: porter と cJSON が所有する入力バッファー (拡張前の旧領域を含む)、作業チャンク、導出した鍵を含む一時構造体、および cJSON ツリーは、成功・失敗の全経路で解放前に容量全体をゼロ消去します。利用側所有の入力や OS・暗号ライブラリ内部の領域は各所有者が管理します。誤りの内容と ERROR トレースには `encrypt_key` などの設定値を含めません。

### 入力型の規則

- **整数の項目** (`uint8` / `uint16` / `uint32`): JSON の整数 (`int64` で正確に表せる値) または十進数の文字列を受け付けます。文字列は先頭の空白と正号 (`+`) を許し、負号 (`-`) は `-1` を受け付ける項目の `"-1"` だけを許します (`"-0"` を含むその他の負数文字列は拒否)。JSON 数値の `-0` は `0` として扱います。小数、指数表記で整数でない値、真偽値、`null`、配列、オブジェクトは型の誤りです。整数として解釈できない文字列は値の誤り、型・項目の範囲外や `4294967295` (専用の値 `-1` の内部表現) は値域の誤りです。
- **文字列の項目**: JSON の文字列だけを受け付けます (数値や真偽値などは型の誤り)。アドレスとホスト名の項目 (`src_addr1` 〜 `src_addr8`、`dst_addr1` 〜 `dst_addr8`、`multicast_group`、`broadcast_addr`) は 1 から 63 byte です (64 byte 以上は値域の誤り)。
- **時間幅の項目**: JSON の文字列で、十進数と `ns`、`us`、`ms`、`s` のいずれかを連結して指定します (`"250ms"`、`"1.5s"`、`"0s"`)。小数はナノ秒まで正確に表せる必要があります。符号、空白、指数表記、ナノ秒未満の非ゼロ端数は受け付けません。有限値は 0 秒以上で、秒部が符号付き 64 ビット整数、ナノ秒部が 0 から 999,999,999 の範囲で表せる必要があります。項目に応じて `"inherit"`、`"disabled"`、`"os-default"` も指定できます。`"infinity"` は現在の時間設定項目では受け付けません。時間幅の値はミリ秒へ丸めずに検査します。
- **文字列の配列の項目** (`pinned_certs`、`peer_names`): 1 要素以上の JSON 配列で、すべての要素が空でない文字列である必要があります。

### サービス ID・重複キー・検証 API と検査範囲

- **サービス ID の表記**: `services` のキーは正規の十進表記の符号付き 64 ビット整数 (`"0"` または任意の `-` に続く `[1-9][0-9]*`、`INT64_MIN` .. `INT64_MAX`) でなければなりません。`"010"`、`"+1"`、`" 1"`、`"-0"` などは `POTR_CONFIG_ISSUE_INVALID_SERVICE_ID` です。
- **重複キー**: `root`、`global`、`services`、各サービス オブジェクト内で同じ名前 (byte 単位・大文字小文字区別) のキーが 2 つ以上ある場合、2 つ目以降を重複キー誤り (`POTR_CONFIG_ISSUE_DUPLICATE_KEY`) とし、重複キーの値は検査しません。重複したサービス ID がある場合はどのサービスも開けず、重複 ID のサービス本文は検査しません。
- **公開の検証・列挙 API**:
    - `potr_config_validate_file()` は設定ファイル全体 (ルート、`global`、全サービス) を検証し、見つけた誤りを `potr_config_issue` としてコールバックへ渡します (トレース出力なし)。ルート構造に誤りがなければ、本文検査前に `on_service` で各サービス ID をファイル順で通知します。また、証明書方式の有効なファイル パスを `on_auth_file` で通知します。構文・読み取り・メモリ不足を除き、独立した項目とサービスのすべての誤りを報告します。
    - `potr_config_list_service_ids()` と `potr_config_service_ids_free()` は、ルートの構造とサービス ID の正規性を検証した上で、定義された ID をファイル順で返します。

Table: 設定操作ごとの検査範囲

| 誤りの場所と内容 | `potr_config_validate_file()` | `potr_config_list_service_ids()` | `potr_service_open_from_config()` / `potr_service_get_type()` |
|---|---|---|---|
| 文書全体の構文・生 NUL・文字列内 `\u0000` | 拒否 | 拒否 | 拒否 |
| ルートの構造 (知らないキー・不正 ID・重複 ID) | 拒否 | 拒否 | 無関係な ID の誤りも拒否 |
| `global` 本体の誤り | 拒否 | 検査しない | 拒否 |
| 指定サービス本体の誤り | 拒否 (全サービス) | 検査しない | 拒否 |
| ほかのサービス本体の誤り | 拒否 (全サービス) | 検査しない | 検査しない |

## global オブジェクト

すべてのサービスに適用されるグローバル設定です。範囲外の値、解釈できない値、重複キー、知らないキーはすべて `POTR_ERR_INVALID_CONFIG` になります。

Table: global オブジェクトの設定項目一覧

| キー | 型 | 値域 | 既定値 | 説明 |
|---|---|---|---|---|
| `window_size` | uint16 | 2〜256 | 64 | スライディング ウィンドウ サイズ (パケット数) |
| `max_payload` | uint16 | 64〜65,411 | 1,376 | 1 パケットで送るペイロードの上限バイト数 |
| `max_message_size` | uint32 | `max_payload` 以上 (4,294,967,294 以下) | 65,535 | 1 件のメッセージの最大長 (バイト)。送信できる長さと、受信して利用側へ渡す長さの両方の上限。推奨する最小値は 1,376 |
| `send_queue_depth` | uint32 | 2〜4,294,967,294 | 1,024 | 非同期送信キューの最大エントリ数 |
| `udp_health_interval` | 時間幅文字列 | 正値または `disabled` | `3s` | UDP 通信種別の PING 送信判定間隔。`disabled` で無効化します |
| `udp_health_timeout` | 時間幅文字列 | 正値または `disabled` | `10s` | UDP 通信種別の受信タイムアウト。`disabled` で無効化します |
| `tcp_health_interval` | 時間幅文字列 | 正値または `disabled` | `10s` | TCP 通信種別の定周期 PING 送信間隔。`disabled` で無効化します |
| `tcp_health_timeout` | 時間幅文字列 | 正値または `disabled`。有限値は RECEIVER 初回先読み用の 3 倍が時間幅の値域内 | `31s` | TCP 通信種別の PING 応答待機タイムアウト。RECEIVER の初回先読みは 3 倍を使用します |
| `tcp_close_timeout` | 時間幅文字列 | 0 以上の有限値 | `5s` | TCP 通信種別の close 全体の最大待機時間。受付済み API の通信待機の回収、送信キューの排出、FIN の送信、FIN_ACK の待機で 1 つの絶対期限を共有します。`0s` は各待機を即座に打ち切ります |
| `reorder_timeout` | 時間幅文字列 | 0 以上の有限値または `inherit` | 種別ごと (RAW モードは `10ms`、ほかは `0s`) | 追い越されたパケットを待つ時間。値を指定した場合は、全種別でその値を使います。`inherit` は省略と同じです |
| `flow_control_capacity` | uint32 | 0〜4,294,967,294 (0 は無効) | 0 | 受信側の通知キュー容量 (バイト)。`global` では `-1` 指定不可。0 以外では余裕が `max_message_size` 以上必要 |
| `flow_control_suppress_percent` | uint32 | 0〜100 (0 は既定値) | 80 | 受信側が抑制を要求するしきい値 (%) |
| `flow_control_resume_percent` | uint32 | 0〜99 (0 は既定値) | 50 | 受信側が解除するしきい値 (%)。実効値は `suppress_percent` 未満が必要 |
| `flow_control_request_interval` | 時間幅文字列 | 正の有限値 | `200ms` | 抑制の要求の再送周期 |
| `flow_control_request_lifetime` | 時間幅文字列 | 正の有限値 | `1s` | 抑制の要求の有効期限。実効値は `flow_control_request_interval` より大きい値が必要 |
| `flow_control_excluded_receiver_count` | uint32 | `-1`、0〜4,294,967,294 (0 は既定値) | 1 | 除外・切断する受信者 / ピア数の上限 (台)。`-1` で台数上限を無効化 |
| `flow_control_excluded_receiver_percent` | uint32 | `-1`、0〜100 (0 は既定値) | 10 | 除外・切断する受信者 / ピア数の上限 (%)。`-1` で割合上限を無効化 |
| `flow_control_grace` | 時間幅文字列 | 正の有限値 | `200ms` | 遅い相手が全体を止めてよい猶予時間 |
| `flow_control_feedback_percent` | uint32 | 0〜100 (0 は既定値) | 5 | 監視対象から受けるフロー制御パケット数の予算 (DATA 100 パケットあたり) |
| `flow_control_monitored_receiver_count` | uint32 | 0〜64 (0 は下限なし) | 4 | 監視対象として選ぶ受信者数の下限。`global` では `-1` 指定不可 |
| `flow_control_receive_buffer_percent` | uint32 | `-1`、0〜100 (0 は既定値) | 100 | OS 受信バッファーに基づく送出上限の割合 (%)。`-1` で無効化 |
| `udp_receive_buffer_size` | uint32 | `-1`、0〜4,294,967,294 (0 は既定値) | 4,194,304 | UDP ソケットへ要求する受信バッファーの大きさ (バイト)。`-1` で要求しない |

### window_size の影響

ウィンドウ サイズは再送可能な過去パケット数の上限です。  
送信側ウィンドウが満杯になると最古エントリが evict (削除) されます。  
evict 済みの通番を受信者が NACK で要求した場合、REJECT を返します。

通信の安定性を高めるには、往復遅延時間と送信レートに応じてウィンドウ サイズを調整してください。

既定値 (`window_size` = 64、`max_payload` = 1,376) では、送信と受信の保持領域として、セッションごとに約 190 KB (64 ビット環境で 189,696 byte) を確保します。`unicast_bidir_n1` のサーバーは、接続するピアごとに同じ領域を確保します。  
RAW モード (`unicast_raw_group` を含む) は再送しないため、送信の保持領域を確保しません。受信の保持領域だけを確保し、大きさは上の約半分です。

受信の保持領域は、相手が 1,376 バイトで送出しても受け取れるように、`max_payload` と 1,376 バイトの大きいほうで確保します。`max_payload` を 1,376 バイトより小さくしても、受信の保持領域は減りません (`window_size` が 64 の場合、セッションごとに 94,848 byte)。  
接続する相手が多い構成での見積もりは、[サイジング](sizing.md#受信の保持領域) を参照してください。

### max_payload の影響

1 パケットで送るペイロードの上限です。  
`potr_service_send()` で送信するデータが 1 パケットに収まらない場合、複数のフラグメントに分割されます。

UDP では、自局の NIC の MTU が小さい場合、サービスを開くときに、自動的に「MTU − 124」バイトまで小さくします。小さくしたときは、診断出力に、`payload limit is` に続けて実際の上限を出します。設定を変える必要はありません。詳細は [通信プロトコル仕様 の MTU とペイロード上限](protocol.md#mtu-とペイロード上限) を参照してください。

`max_payload` は、自局が送るパケットの大きさを決めます。受け取れる大きさは、`max_payload` と 1,376 バイトの大きいほうです。  
両端の `max_payload` は、同じ値でなくても構いません。相手の値は、相手から届くパケットで分かるため、送る大きさを相手に合わせて自動的に小さくします。`unicast_bidir_n1` と `unicast_raw_group` では、ピアごとに合わせます。`unicast`、`multicast`、`broadcast` では、受信者の値の最小値に合わせます。

次の 2 つの場合は、受信側に合わせられません。

- `unicast_raw`、`multicast_raw`、`broadcast_raw` では、受信側からパケットが届かないため、自局の上限の大きさで送ります。1,376 バイトを超える値を指定する場合は、受信側にも送信側以上の値を指定してください。
- `unicast`、`multicast`、`broadcast` で、受信側の `health_interval` を無効にすると、受信報告が届きません。受信側から NACK かフロー制御のパケットが届くまで、受信側の値を知らないまま送ります。

受信側の値を知る前に送った大きい DATA は、途中で失われると、再送しても届きません。このとき、受信側では切断と接続の通知が 1 回発生し、受信を再開します。  
`health_timeout` が無効の `unicast`、`multicast`、`broadcast` の送信者は、届かなくなった受信者を判定できないため、最も小さい値の受信者が去った後も、小さい大きさのまま送ります。

既定値の 1,376 バイトは、IPv4 と UDP と porter のヘッダー (合計 124 バイト) を加えると、MTU が 1,500 バイトの経路に収まる大きさです。IP の分割が起きないため、分割された断片の 1 つが失われて、パケット全体を失うことがありません。

Table: `max_payload` を変更する条件

| 変更 | 条件 |
|---|---|
| 大きくする | 経路の MTU が 1,500 バイトより大きい場合 (ジャンボ フレームなど)、または TCP で 1 回の送出を大きくする場合。UDP では「経路の MTU − 124」を指定する |
| 小さくする | 自局の NIC の先に、MTU が自局の NIC より小さい経路がある UDP の場合 (VPN やトンネルなど)。porter は途中の経路の MTU を調べないため、「経路の MTU − 124」以下にする |

受け取れる大きさを超えるパケットは、UDP では破棄し、TCP では接続を切断します。どちらの場合も、通信記録に結果の値 25 を残し、診断出力に「packet too large」を含む警告を出します。  
警告は、破棄した件数が 1、2、4、8 のように 2 倍になるたびに 1 回だけ出します。Windows の UDP では、送信元のアドレスを取得できないため、警告の送信元は `unknown` になります。

### max_message_size の影響

`max_message_size` は、送信側では 1 回の `potr_service_send()` で送信できる長さの上限、受信側では利用側へ渡すメッセージの長さの上限です。

受信側は、自局の `max_message_size` を超えるメッセージを、利用側へ渡さずに破棄します。1 パケットで届いた場合、分割して届いた場合、圧縮して届いた場合のどれも同じです。圧縮したメッセージは、展開後の長さで判定します。利用側は、`max_message_size` の大きさの領域を用意すれば、受信したデータを必ず収められます。

破棄したことは、診断出力に残します。圧縮していないメッセージでは「message too large」を含む警告を、破棄した件数が 1、2、4、8 のように 2 倍になるたびに 1 回だけ出します。圧縮したメッセージでは、展開に失敗したことのエラーを出します。

**推奨する最小値は 1,376 バイトです。** 1,376 バイト以上であれば、既定の設定の相手から 1 パケットで届くメッセージを破棄しません。1,376 バイトより小さい値も指定できますが、その場合は、送信側の `max_message_size` と `max_payload` も、その値以下にしてください。

### reorder_timeout の使い所

`reorder_timeout` は、通番が飛んだときに、追い越されたパケットを待つ時間です。  
2 経路以上の構成で、片方の経路で失ったパケットの複製が、もう片方の経路から少し遅れて届く場合に、不要な再送の要求や、データの欠落を避けられます。

Table: 省略した場合の待つ時間

| 通信種別 | 待つ時間 | 理由 |
|---|---|---|
| `*_raw` (`unicast_raw_group` を含む) | 10 ミリ秒 | 再送しないため、待たずに飛ばすと、後から届いたデータを失う |
| それ以外 | 0 (待たない) | 追い越されてもデータを失わず、待たないほうが早く再送を求められる |

値を指定した場合は、全種別でその値を使います。`0s` を指定すると、RAW モードでも待ちません。  
構造体の直接指定では、省略を `POTR_TIME_CONTROL_INHERIT` で表します。0 で初期化した構造体は `0s` の指定と同じで、RAW モードでも待ちません。

Table: 構成別の reorder_timeout 推奨設定

| 構成 | 推奨値 | 理由 |
|---|---|---|
| 単一パス・同一 LAN | 省略 | 遅延変動が小さく追い越しが極めて稀な環境 |
| マルチパス (2 経路以上) | 省略、または `10ms`〜`30ms` | 経路差異で数 ms〜数十 ms の追い越しが起こりうる |
| 遅延変動が大きい経路 (無線 LAN や多段中継など) | `30ms`〜`100ms` | 遅延変動が大きく再順序付けが頻繁に発生する環境 |

- 設定値を大きくするほど、追い越しを吸収できますが、NACK の遅延 (再送の遅延) も増加します。
- RAW モードでは、欠番の後ろのデータを渡すまでの遅延になります。リアルタイム性の要件と合わせて調整してください。
- `unicast_bidir_n1` のサーバーでは、ピアごとに待ちます。
- 待つ時間を過ぎた後に届いたパケットは、通常モードでは正常に受信ウィンドウへ取り込みます。RAW モードでは、飛ばした通番として捨てます。

### マルチキャスト/ブロードキャスト通常モードでの NACK 分散

`multicast` / `broadcast` の通常モードかつ `reorder_timeout > 0` の場合、複数の受信者が同一欠番を同時に NACK すると送信者への負荷が集中します (NACK implosion)。

これを回避するため、タイマー起動時に **100%〜200%** の範囲でランダムなジッタを自動付加します。

Table: 通信種別ごとの実効並べ替えタイムアウト

| 通信種別 | 実効タイムアウト |
|---|---|
| `unicast` / `unicast_bidir` / `unicast_bidir_n1` | `reorder_timeout` (固定) |
| `multicast` / `broadcast` (通常モード) | `reorder_timeout` 〜 `reorder_timeout × 2` (ランダム分散) |
| `*_raw` (RAW モード全種別) | `reorder_timeout` (固定。NACK を送らないため分散しない) |

- ジッタは monotonic クロックのナノ秒部を乱数源とするため、外部 RNG への依存はありません。
- `reorder_timeout = "20ms"` に設定すると実際のタイマーは **20〜40 ms** の範囲に分散されます。
- NACK が遅延する分だけ再送が遅れる可能性があるため、`reorder_timeout` の設定値には余裕を持たせてください。

### フロー制御の設定

フロー制御は、受信側の利用側コールバックの処理が追い付かないときに、受信側の要求で送信側が新しい DATA の送出を止める仕組みです。  
受信側は、抑制の要求と解除に加えて、「この通番まで送ってよい」という送出上限を送信側へ知らせます。送信側は送出上限に達したら自分で止まります。  
パケットの形式と送受信側の動作は [プロトコル仕様](protocol.md) の「フロー制御」を参照してください。

通知キューの占有量に基づくフロー制御は、受信側の構成で `flow_control_capacity` を指定した場合に働きます。  
これとは別に、`unicast`、`multicast`、`broadcast`、`unicast_bidir`、`unicast_bidir_n1` の受信側は、容量の指定によらず、OS の受信バッファーに基づく送出上限を送信側へ知らせます (既定で有効)。後述の「OS の受信バッファーに基づく送出上限」を参照してください。  
送信側は、自身の設定によらず、受けた抑制の要求と送出上限に常に従います。  
RAW モード (`unicast_raw` / `multicast_raw` / `broadcast_raw`) は、フロー制御の設定を無視します。

Table: フロー制御の設定を使う側

| 設定 | 使う側 |
|---|---|
| `flow_control_capacity`、`flow_control_suppress_percent`、`flow_control_resume_percent`、`flow_control_request_interval` | 受信側 (双方向の通信種別では両端) |
| `flow_control_request_lifetime` | 送信側 (双方向の通信種別では両端)。`multicast` / `broadcast` の受信側は、監視対象の一覧の有効期限にも使います |
| `flow_control_excluded_receiver_count`、`flow_control_excluded_receiver_percent`、`flow_control_grace` | `multicast` / `broadcast` の送信側、および `unicast_bidir_n1` のサーバー |
| `flow_control_feedback_percent`、`flow_control_monitored_receiver_count` | `multicast` / `broadcast` の送信側 |
| `flow_control_receive_buffer_percent` | `unicast`、`multicast`、`broadcast`、`unicast_bidir`、`unicast_bidir_n1` の受信側 (双方向の通信種別では両端) |

#### 値の決まり方

- `global` の整数値は、そのまま使います。`flow_control_capacity` の `0` は「無効」、`flow_control_monitored_receiver_count` の `0` は「下限を指定しない」です。時間幅は文字列で指定し、正値を使います。
- サービス側の整数項目は、`0` と省略で「`global` の値を使用」します。時間幅のサービス項目は、省略または `inherit` で「`global` の値を使用」します。
- サービス側で「無効」にする場合は、`-1` を指定します。`-1` を指定できるのは、サービス側の `flow_control_capacity`、`flow_control_monitored_receiver_count` と、`global` とサービス側の `flow_control_excluded_receiver_count`、`flow_control_excluded_receiver_percent`、`flow_control_receive_buffer_percent`、`udp_receive_buffer_size` だけです。その他の項目は、負号付きの値を受け付けません。
- `flow_control_excluded_receiver_count`、`flow_control_excluded_receiver_percent`、`flow_control_receive_buffer_percent`、`udp_receive_buffer_size` は既定で有効で、`0` が「既定値を使用」(サービス側では「`global` の値を使用」) を表すため、`global` でも `-1` で無効 (要求しない) にできます。
- `flow_control_excluded_receiver_count` と `flow_control_excluded_receiver_percent` の両方が無効の場合は、どの受信者も除外しません (送信側は、止める状態の受信者に合わせて止まり続けます)。
- `flow_control_monitored_receiver_count` の「無効」(サービス側の `-1`、`global` の `0`) は、監視する数の下限を設けないことを表します。
- `potr_service_def` と `potr_global_config` を直接指定する場合は、`-1` の代わりに `POTR_FLOW_CONTROL_DISABLED` を指定します。
- `potr_global_config` を直接指定する場合、整数のしきい値、`flow_control_excluded_receiver_count`、`flow_control_excluded_receiver_percent`、`flow_control_feedback_percent`、`flow_control_receive_buffer_percent`、`udp_receive_buffer_size` の `0` には既定値を使います。時間幅のメンバーは `potr_time_setting` の制御値と時間幅を指定します。ゼロ初期化した時間幅のメンバーは、制御値が `POTR_TIME_CONTROL_VALUE` で時間幅が 0 秒の指定になり、既定値や `inherit` の選択にはなりません。0 秒を受け付けない項目は、時間幅か制御値を明示します。

```jsonc
{
  "global": {
    // 全サービスの受信側で、容量 4 MiB のフロー制御を有効にする
    "flow_control_capacity": 4194304,
    // 1 対 N の猶予時間を 300 ms にする
    "flow_control_grace": "300ms"
  },
  "services": {
    "1001": {
      "type": "multicast",
      "src_addr1": "192.168.1.20",
      "dst_port": 6001,
      "multicast_group": "239.0.0.1",
      // このサービスは除外を行わず、すべての受信者に合わせる
      "flow_control_excluded_receiver_count": -1,
      "flow_control_excluded_receiver_percent": -1
    },
    "1002": {
      "type": "unicast",
      "src_addr1": "192.168.1.20",
      "dst_addr1": "192.168.1.10",
      "dst_port": 5002,
      // このサービスはフロー制御を使わない
      "flow_control_capacity": -1
    },
    "1003": {
      "type": "unicast",
      "src_addr1": "192.168.1.20",
      "dst_addr1": "192.168.1.10",
      "dst_port": 5003,
      // このサービスの受信側は、OS の受信バッファーに基づく送出上限を使わない
      "flow_control_receive_buffer_percent": -1
    }
  }
}
```

#### 容量の決め方

占有量が容量を超えると、受信側は超えた DATA を破棄し、その相手との通信を切断として通知します。  
送出上限により、送信側は占有量が要求のしきい値に達する付近で止まります。要求のしきい値から容量までの余裕「容量 × (100 − `flow_control_suppress_percent`) ÷ 100」は、送出上限で抑えられない次の量を受け止めるために使います。

Table: 容量の余裕で受け止める量

| 余裕で受け止める量 | 目安 |
|---|---|
| 圧縮した DATA の展開による増加 | 展開後の大きさと `max_payload` の差 |
| 最初の送出上限が届く前に送出された DATA | 初期の幅 (4 パケット) |
| 送出上限を 1 パケット分超える送出と、フラグメントの途中にある DATA | `max_message_size` 程度 |

余裕が `max_message_size` 未満の構成は、検証およびサービスを開く処理が設定エラー (`POTR_ERR_INVALID_CONFIG`) を返します。フラグメントの途中にあった最大長のメッセージ 1 件が、送出上限で止まった後に完成するだけで、容量を超えるためです。  
既定の要求のしきい値 (80%) では、容量が `max_message_size` の 5 倍以上であることに相当します。要求のしきい値を 100% にした構成は、余裕が 0 になるため、容量が 0 でない限り設定エラーになります。

送出上限は、容量の超過を完全には防ぎません。圧縮した DATA、最初の送出上限が届く前の初期の幅 (4 パケット) の送出、一対多で除外された受信者、一対多で監視対象に選ばれていない受信者は、抑制の要求が働き、それでも容量を超えた場合は切断になります。  
余裕が不足する場合は、容量を大きくするか、`flow_control_suppress_percent` を小さくします。

- 容量は、メモリ使用量の厳密な上限ではありません。占有量は DATA のバイト数だけを数え、通知ごとの管理情報は含みません。
- `unicast_bidir_n1` のサーバーは、占有量をピアごとに数えます。メモリ使用量の目安は「容量 × 接続中のピア数」です。

#### 再送周期と有効期限

Table: 抑制の要求の再送周期と有効期限

| 設定 | 既定値 | 意味 |
|---|---|---|
| `flow_control_request_interval` | 200 ms | 受信側が、要求中の間に抑制の要求を再送する周期です。フロー制御が有効な受信側は、受信スレッドの待ち時間の上限をこの値にします。 |
| `flow_control_request_lifetime` | 1,000 ms | 送信側が、受けた抑制の要求を有効とみなす時間です。送出上限で止まっている間に、相手からのパケットが途絶えたとみなして送出上限を破棄するまでの時間にも使います。 |

既定値は、要求の再送が数回続けて失われても抑制が外れず、受信側が停止した場合も約 1 秒で送信側が送出を再開する組み合わせです。

- `flow_control_request_interval` と `flow_control_request_lifetime` は、送信側と受信側で同じ値を構成してください。受信側の再送周期が送信側の有効期限以上の場合、要求の再送の間に抑制が外れます。この組み合わせは、片側の構成からは検査できません。
- 経路の損失が多い場合は、有効期限を再送周期の 5 倍以上に保ったまま、再送周期を短くします。再送周期を短くすると、抑制の要求のパケットが増えます。
- 受信側が停止したときに、送信側が早く送出を再開する必要がある場合は、有効期限を短くします。有効期限を短くすると、抑制の要求の喪失が続いたときに、抑制が外れやすくなります。

通知された送出上限で止まっている間は、相手から何らかのパケット (フロー制御パケット、受信報告、NACK、PING、DATA) が届いている限り、有効期限が経過しても送出上限を破棄しません。失われた通知は、問い合わせで回復します。最初の問い合わせは、止まり始めてから 10 ms 後に送り、以後の間隔は 2 倍ずつ延ばして、`flow_control_request_interval` を上限とします。有効期限の間、相手から何も届かない場合は、相手がいないものとして送出上限を破棄します。破棄の後に相手からパケットが届いた場合は、その時点から初期の幅 (4 パケット) までに送出を抑え、問い合わせを送ります。最初の通知を受ける前の初期の幅で止まっている間は、相手からパケットが届いていても、有効期限の後に相手がいないものとして扱います。

#### OS の受信バッファーに基づく送出上限

UDP では、送信側が連続して送出すると、受信スレッドが読み出すより速くパケットが届き、受信側の OS の受信バッファーがあふれます。あふれた DATA の数が送信側の再送用の保持範囲 (`window_size`) を超えると、再送できずに切断になります。  
これを防ぐため、受信側は、OS の受信バッファーに収まると見積もった DATA パケットの数 (受信バッファーの幅) を求め、送出上限の許可数をこの幅で抑えます。

Table: OS の受信バッファーに基づく送出上限が働く受信側

| 通信種別 | 働く受信側 |
|---|---|
| `unicast` | 受信者 |
| `multicast`、`broadcast` | 受信報告を送る構成 (実効 `health_interval` が `disabled` ではない) の受信者。送出上限を知らせるのは、送信側が選んだ監視対象の受信者だけ |
| `unicast_bidir`、`unicast_bidir_n1` | 両端 (双方向のそれぞれに働く) |
| `tcp`、`tcp_bidir`、RAW モード | 働かない (TCP は下位の通信が受信バッファーを守り、RAW モードは再送を行わない) |

受信バッファーの幅は、次の式で求めます。

```text
パケット長           = ヘッダー長 (96) + max_payload + 認証タグ長 (16)
1 パケットの見積もり = 2 × パケット長 + 2,048
受信バッファーの幅   = OS の受信バッファーの大きさ × flow_control_receive_buffer_percent ÷ 100
                       ÷ 1 パケットの見積もり (切り捨て)
```

- OS の受信バッファーの大きさは、サービスを開くときに、受信に使うソケットから取得した値 (cplat の `cplat_socket_get_receive_buffer_size()` が返す、OS の `SO_RCVBUF` の取得値) です。経路が複数ある場合は、最も小さい値を使います。
- 認証タグ長は、暗号化の有無によらず加えます。
- 幅が 4 未満になる場合は、4 とします。この下限は、全体の幅に適用します。
- `unicast_bidir_n1` のサーバーは、すべてのピアが 1 つのソケットを共有するため、全体の幅を送信中のピアの数で割ります (切り捨て)。ピアごとの幅が 4 未満になる場合は、順番に、4 パケットずつ許可します。順番の許可の規則は、[プロトコル仕様](protocol.md) の「N 対 1 サーバーの幅の配分と順番の許可」を参照してください。
- ソケットから大きさを取得できなかった場合は、警告を診断出力に記録し、そのサービスでは OS の受信バッファーに基づく送出上限を使いません。
- 容量 (`flow_control_capacity`) も指定した受信側は、占有量による許可数と受信バッファーの幅の小さいほうを許可数にします。

1 パケットの見積もりは、パケット 1 個が OS の受信バッファーを使う量の、安全側の見積もりです。Linux は、受信したパケットを、データの長さではなく、管理情報を含む確保済みの領域の大きさで数えます。領域は 2 のべき乗の大きさで確保されるため、最大でデータの長さの約 2 倍に管理情報を加えた量になります。Windows も同じ式を使います。

Table: 受信バッファーの幅の例

| 構成 | OS の受信バッファーの大きさ | 受信バッファーの幅 | 送出上限の更新 |
|---|---|---|---|
| 要求しない Linux (`net.core.rmem_default`)、`max_payload` 1,376 | 212,992 byte | 42 パケット | 21 パケットにつき 1 個 |
| 既定の要求 4 MiB で、Linux の `net.core.rmem_max` が既定 (212,992) のまま、`max_payload` 1,376 | 425,984 byte (取得値) | 84 パケット | 42 パケットにつき 1 個 |
| 取得値が 4 MiB、`max_payload` 1,376 | 4,194,304 byte | 834 パケット | 417 パケットにつき 1 個 |
| 要求しない Windows、`max_payload` 1,376 | 65,536 byte | 13 パケット | 7 パケットにつき 1 個 |
| 既定の要求 4 MiB のあと、Linux の `net.core.rmem_max` が既定のままの `unicast_bidir_n1` のサーバーで、送信中のピアが 4 つ | 425,984 byte (取得値) | ピアごとに 21 パケット | ピアごとに 11 パケットにつき 1 個 |

受信側は、前回知らせた範囲の半分を受信するたびに送出上限を更新するため、更新のフロー制御パケットは「受信バッファーの幅 ÷ 2」(切り上げ) パケットにつき 1 個です。幅が大きいほど更新が減り、一時的な遅れを受け止められます。あふれの回避と処理件数を両立させるには、OS の受信バッファーを大きくします。幅は、OS の受信バッファーの大きさに比例します。

Linux は、`SO_RCVBUF` の設定値を 2 倍にして保持し、設定値は `net.core.rmem_max` で切り詰めます。`net.core.rmem_max` が既定 (212,992) のままの場合、4 MiB の要求は 212,992 に切り詰められ、取得値は 425,984 byte になります。要求しない場合の取得値は、`net.core.rmem_default` の 212,992 byte です。したがって、要求によって受信バッファーの幅は約 2 倍 (42 パケットから 84 パケット) になります。幅をさらに大きくするには、`net.core.rmem_max` を大きくする必要があります。`net.core.rmem_max` を 4 MiB 以上にすると、4 MiB の要求は切り詰められず、取得値は 8,388,608 byte、幅は 1,669 パケットになります。Windows では、4 MiB の要求がそのまま受け付けられ、幅は 834 パケットになります。

仮想化された環境などでは、ホスト側のネットワーク アダプターの設定 (受信バッファー、受信キューなど) の見直しが必要になる場合があります。ホスト側の設定は porter の責務の外です。あふれがホスト側で起きると、porter のフロー制御では防げません。

`flow_control_receive_buffer_percent` を小さくすると、幅が小さくなり、あふれに対する余裕が増える代わりに、更新が増えます。

`unicast_bidir_n1` のサーバーは、幅を送信中のピアの数で割るため、送信中のピアが多いほど更新が増え、処理件数が下がります (同じホストの Linux で、4 つのクライアントが要求を送りサーバーが返信する測定では、無効にした場合に比べて約 16% の低下)。処理件数を優先する場合は、OS の受信バッファーを大きくするか、サーバーとクライアントの `flow_control_receive_buffer_percent` を無効にします。無効にした場合、連続送信による OS の受信バッファーのあふれは防げません。

OS の受信バッファーに基づく送出上限は、あふれを完全には防ぎません。次の場合は、欠落が起き、保持範囲を超えると切断になります。

- 一対多の送信側が、初期の幅を適用せず、受信側の最初の受信報告を処理する前に送出する場合。
- `multicast` と `broadcast` で、監視対象に選ばれていない受信者と、除外された受信者。
- `multicast` と `broadcast` で、監視対象に選ばれていない受信者が、臨時の受信報告、または NACK か抑制の要求による選び直しより前に遅れた場合。
- `unicast_bidir_n1` のサーバーで、多数のピアが、最初の送出上限を受ける前に、同時に初期の幅 (4 パケット) の分を送出した場合。
- 再送、PING など、DATA 以外のパケットが多い場合。

一対多の送信側を除き、最初の送出上限が届く前に送出できるのは、初期の幅 (4 パケット) までです。失われた通知は、問い合わせで回復します。届いている間の送出上限の破棄と、未通知のときの扱いは、「再送周期と有効期限」のとおりです。

これらの場合に欠落が問題になるときは、次のいずれかで避けます。

- `multicast` と `broadcast` で、監視する数や除外の設定を見直す (下の「multicast と broadcast の止める判定と除外」および「multicast と broadcast の監視対象」)。
- 送信側の `send_queue_depth` を小さくする。
- 受信側の OS の受信バッファーを大きくする。
- `window_size` を大きくし、欠落からの再送が間に合う範囲を広げる。

#### multicast と broadcast の止める判定と除外

`multicast` と `broadcast` の送信側は、除外していない受信者のうち 1 台でも「止める状態」であれば、新しい DATA の送出を止めます。  
「止める状態」の受信者は、有効な抑制の要求を送ってきている受信者と、受けた送出上限に達している受信者です。

一部の遅い受信者によって全体の送出が止まり続けるのを防ぐため、送信側は、受信者ごとに「その受信者が止める状態で、送信側が送出を止めていた時間」を積算します。

```text
止めていた間     : 積算 = 積算 + 経過時間
止めていない間   : 積算 = 積算 − 経過時間 ÷ 9   (0 を下回らない)
全体が遅い間     : 積算を変えない
積算 ≧ 猶予時間 : その受信者を除外する (除外している数が上限に達していない場合)
```

- 「全体が遅い間」は、止める状態の受信者の数 (除外している活動中の受信者を含む) が、除外する数の上限を超えている間です。この間は、どの受信者の積算も進めず (加算も減算もせず据え置き)、新しく除外もしません。
- 前回の判定からの経過時間は、前回の判定の時点で止める状態だった受信者へ帰属させて加算します。全体が遅い間の判定も、前回の判定の時点で止める状態だった受信者の数で行います。
- 複数の受信者が同時に止める状態で、その数が除外する数の上限以下の場合は、その全員の積算を進めます。
- 除外している数が上限に達している場合は、それ以上除外しません。送信側は、止める状態の受信者に合わせて止まり続けます (全体が遅い状態として扱います)。積算は、猶予時間 (`flow_control_grace`) を上限として保持します。
- 同じ判定で複数の受信者が猶予時間に達した場合は、積算が大きい順 (同じなら受信者の管理表の順) に除外します。

除外する数の上限は、次の式で求めます。

```text
除外する数の上限 = 「flow_control_excluded_receiver_count」と
                   「活動中の受信者数 × flow_control_excluded_receiver_percent ÷ 100 (切り捨て)」の大きいほう
                   ただし、「活動中の受信者数 − 1」を超えない
```

Table: 除外する数の上限の例

| 活動中の受信者数 | 除外する数の上限 (既定の設定) |
|---|---|
| 1 | 0 |
| 3 | 1 |
| 10 | 1 |
| 50 | 5 |
| 100 | 10 |

- 活動中の受信者数は、受信報告が有効期限内に届いている受信者の数 (除外中を含む) です。活動中の受信者が 1 台以下の場合、除外する数の上限は 0 です。
- `flow_control_excluded_receiver_count` と `flow_control_excluded_receiver_percent` の両方を無効 (`-1`) にした場合、除外する数の上限は 0 となり、どの受信者も除外しません。
- 送信側は、除外した受信者の送出上限と抑制の要求を止める判定に使わず、監視対象にも選びません。除外した受信者へ特別な通知は送らず、欠落は NACK で要求し、保持範囲を超えた場合は切断になります。
- 除外は、その受信者が活動中で、かつ受信報告に載った送出上限が送信側の次に割り当てる通番より先にある状態が、猶予時間の 10 倍の間続いた時点で解きます。
- 除外している数は、活動中の受信者だけで数えます。除外した受信者が活動中でなくなった場合 (受信報告が有効期限の間届かない) は、その受信者の除外を解き、積算と除外解除の継続時間の計測を 0 に戻します。
- セッションが変わった受信者は、新しい受信者として扱います。
- 除外と除外の解除は、診断出力 (INFO) に記録します。
- `unicast_bidir_n1` のサーバーで全体を妨げている遅いピアを切断する判定でも、同じ式 (活動中の受信者数を接続中のピア数に置き換えた上限) と前回の判定時点の状態による積算を使います。同時に止める状態にある接続中のピアの数が上限を超えている間は、全体が遅い状態として積算を進めず、切断しません。
- 未通知の状態で初期の幅 (4 パケット) で止まっている間は、相手からパケットが届いていても、止まり始めてから有効期限 (`flow_control_request_lifetime`) が経過した時点で相手がいないものとして扱います。TCP (`tcp`、`tcp_bidir`) では、セッションの採用で通知を取り消さず、接続・再接続時に未通知と要求なしへ戻します。
- 活動中の受信者数は受信報告で把握するため、`multicast` と `broadcast` の受信側で容量を指定する場合は、実効 `health_interval` を `disabled` にしないでください。
- 受信者が再起動すると、古いセッションの記録が `health_timeout` の間、活動中の受信者数に残ります。

#### multicast と broadcast の監視対象

`multicast` と `broadcast` で受信者の全員が送出上限を知らせると、送信側が受けるフロー制御パケットの数が、受信者の台数に比例します。これを避けるため、送出上限を知らせる受信者を、送信側が選んだ監視対象に限ります。  
抑制の要求と解除は、監視対象かどうかによらず、容量を指定した受信者の全員が送ります。

送信側は、除外していない活動中の受信者のうち、受信報告に載った送出上限から求めた余裕 (受信者の送出上限 − 送信側が次に割り当てる通番) と 1 以上の許可数の上限の記録があるものを候補とし、余裕が小さい (遅い) 受信者から「監視する数」の受信者を監視対象に選びます。許可数の上限が 0 の受信者は候補から外します。余裕が同じ受信者の間では、現在の監視対象を優先し、その次に監視対象でなくなってからの時間が長い受信者 (一度も監視対象になっていない受信者を最も長いものとして扱う)、それも同じ場合は管理表の順で選びます。監視対象でない受信者 (除外している受信者を除く) から NACK または抑制の要求を受けた場合は、その受信者の余裕を 0 として扱い、次の受信報告を待たずに選び直します。  
送信側は、監視対象の一覧を、監視対象が変わった時点と `flow_control_request_interval` の周期で、DATA と同じ宛先へ送ります。さらに、送出する DATA があるのに監視対象の送出上限で止まっている間は、問い合わせと同じ間隔 (10 ms 後から 2 倍ずつ、`flow_control_request_interval` を上限) で一覧を送出し直します。監視対象の受信者は、採用している送信者から自身を含む一覧を受けるたびに、その時点の状態と送出上限をフロー制御パケットで 1 回応答します。受信者は、一覧を `flow_control_request_lifetime` の間受け取らなかった場合、監視対象でなくなったものとして扱います。

```text
通知の見込み     = 監視対象の各受信者の「2 ÷ 許可数の上限」の合計   (DATA 1 パケットあたりのフロー制御パケットの数)
条件             : 通知の見込み ≦ flow_control_feedback_percent ÷ 100
監視する数       : 条件を満たす最大の数
                   ただし、flow_control_monitored_receiver_count (下限) 以上、監視する数の上限と候補の数以下
監視する数の上限 = 64 と「(max_payload − 2) ÷ 16 (切り捨て)」の小さいほう
```

Table: 監視する数の例

| 受信者の OS の受信バッファー | 許可数の上限 | 予算 5% に収まる数 | 監視する数 (既定の下限 4 台を適用) |
|---|---|---|---|
| 要求しない Linux (212,992 byte) | 41 | 1 | 4 (候補が 4 台未満の場合は、全員) |
| 既定の要求後、`net.core.rmem_max` が既定の Linux (425,984 byte) | 83 | 2 | 4 (候補が 4 台未満の場合は、全員) |
| 1 MiB | 206 | 5 | 5 |
| 4 MiB | 826 | 20 | 20 |

- `flow_control_monitored_receiver_count` は監視する数の下限です。既定値は 4 台です。受信者が 4 台以下の構成では、OS の受信バッファーの大きさによらず、全員を監視します。`0` は下限を指定しないことです。予算の条件を満たす数が、そのまま監視する数になります。
- 予算だけで決めると、受信バッファーの幅が小さい場合に、監視する数が 1 台か 2 台になり、監視対象でない受信者が、あふれによる欠落から回復できずに、切断になることがあります。受信者が多い構成では、予算による数が下限を上回る場合に、予算による数になります。
- 監視対象の外の健全な受信者が合図を送る間もなく遅れた場合 (OS が受信スレッドを止めた場合など) は、OS の受信バッファーがあふれ、再送で回復します。あふれを確実に防ぐ受信者を増やすには、OS の受信バッファーを大きくするか、`flow_control_monitored_receiver_count` または `flow_control_feedback_percent` を大きくします。
- 受信者が再起動すると、古いセッションの項目が `health_timeout` の間、活動中の受信者として残ります。古い項目が監視対象に選ばれている場合、その間、監視対象の 1 台分が働きません。

### health_interval と health_timeout の関係

グローバル設定の `udp_*` / `tcp_*` は、コードの組み込み既定値に次ぐ「サービス定義へ適用する既定値」です。最終的な動作は、通信種別に応じて選ばれたグローバル既定値に対し、`services` 内にあるサービスの `health_interval` / `health_timeout` を重ねた実効値で決まります。実効 `health_interval` が正の時間幅の場合、UDP の通信種別は設定周期で PING を送信します。`unicast`、`multicast`、`broadcast` は DATA の送信中も送信し、片方向の RAW (type 1-3) は「最後の PING または有効 DATA 送信」から本値経過時だけ送信します。TCP は実効 `health_interval` にかかわらず接続直後に bootstrap PING を送信し、正の時間幅の場合だけ定周期 PING と timeout 監視を有効にします。

Table: 通信モデル別のヘルス チェック動作

| 通信モデル / 種別 | PING 送信 | タイムアウト監視 |
|---|---|---|
| 一方向 UDP (`unicast` / `multicast` / `broadcast` / `*_raw`) | SENDER は open 直後の即時 PING を送信せず、`health_interval` ごとに PING を送信します。RAW モードだけは、有効 `DATA` の送信中は PING を送信しません。RECEIVER は返信しません。 | RECEIVER が有効な `PING` / `DATA` の最終受信時刻を監視 |
| 双方向 UDP (`unicast_bidir` / `unicast_bidir_n1`) | 各エンドポイント / 各ピアが周期送信し、要求には即応答します。 | 各エンドポイント / 各ピアが最終受信時刻を監視 |
| TCP (`tcp`) | 接続直後に bootstrap PING を送信します。正の `health_interval` のときだけ SENDER が周期送信し、RECEIVER が応答します。 | 正の `health_interval` のときだけ SENDER は PING 応答待機、RECEIVER は PING 要求到着を監視 |
| 双方向 TCP (`tcp_bidir`) | 接続直後に両端が bootstrap PING を送信します。正の `health_interval` のときだけ両端が周期送信し、要求には即応答します。 | 正の `health_interval` のときだけ両端が PING 応答待機と PING 要求到着を監視 |

一方向 UDP (type 1-6) の RECEIVER は、有効な `PING` または `DATA` を受信すると `health_alive` を立てて `POTR_EVENT_CONNECTED` を発火します。`health_interval` が `disabled` で PING 送信が無効でも、有効な `DATA` が到着すれば CONNECTED します。ただし、大きいパケットを受け取れない受信者は、DATA の送信中の小さい PING で送信者を知ることもできません。双方向 UDP は、PING の送受信で CONNECTED します。TCP は `health_interval` が `disabled` でも bootstrap PING の往復により CONNECTED できますが、定周期 PING と timeout 監視は無効になります。

双方向 UDP (`unicast_bidir` / `unicast_bidir_n1`) は、相手が返してきた PING ペイロードに `POTR_PING_STATE_NORMAL` が含まれて初めて `CONNECTED` します。したがって実効 `health_interval` が `disabled` の構成では、`health_timeout` の指定にかかわらず初回 `CONNECTED` に到達しません。

Table: ヘルス チェック設定値とその効果

| 設定 | 効果 |
|---|---|
| `udp_health_interval = "disabled"` | UDP 通信種別に適用する既定の PING 周期を無効にします。サービス側で `health_interval` を `inherit` にするか省略した場合、UDP サービスの実効 PING 周期は無効になります。双方向 UDP ではこの状態のまま `CONNECTED` しません。 |
| `udp_health_timeout = "disabled"` | UDP 通信種別に適用する既定のタイムアウトを無効にします。サービス側で `health_timeout` を `inherit` にするか省略した場合、UDP サービスの実効タイムアウト監視は無効になります。 |
| `tcp_health_interval = "disabled"` | TCP 通信種別に適用する既定の定周期 PING 周期を無効にします。サービス側で `health_interval` を `inherit` にするか省略した場合、TCP サービスは bootstrap PING の往復だけで CONNECTED し、その後の定周期 PING は送信しません。 |
| `tcp_health_timeout = "disabled"` | TCP 通信種別に適用する既定のタイムアウトを無効にします。サービス側で `health_timeout` を `inherit` にするか省略した場合、TCP サービスの PING 要求 / 応答監視は無効になります。 |
| サービスの `health_interval = "disabled"` | そのサービスのヘルス チェック間隔を無効にし、グローバルの間隔を上書きします。参加者全員が送受信する構成では、実効値が正の時間幅でない場合は設定エラーです。 |
| サービスの `health_timeout = "disabled"` | そのサービスのヘルス チェック タイムアウトを無効にし、グローバルのタイムアウトを上書きします。参加者全員が送受信する構成では、実効値が正の時間幅でない場合は設定エラーです。 |

参加者全員が送受信する構成 (GROUP) では、`health_interval` と `health_timeout` の実効値の両方が正の時間幅であることと、`health_timeout` が `health_interval` より長いことが必要です。期限が間隔以下では、次の PING が届く前に期限が切れ、周期ごとに切断と接続を繰り返すためです。省略または `inherit` の場合は、UDP または TCP のグローバル設定を適用した実効値で検査します。どちらかの実効値が `disabled` または時間幅 0 の場合と、`health_timeout` が `health_interval` 以下の場合は、制約の設定エラー (`CONSTRAINT` / `POTR_ERR_INVALID_CONFIG`) です。片方向の通信種別では、無効化を指定でき、期限と間隔の大小は検査しません。設定ファイルと構造体の直接指定で、同じ矛盾を検出します。

## services の各サービス

`services` のキーには、十進文字列のサービス ID を指定します。

### 全通信種別で共通のフィールド

Table: 全通信種別共通のサービス設定項目

| キー | 型 | 必須 | 説明 |
|---|---|---|---|
| `type` | 文字列 | 必須 | `unicast` / `multicast` / `broadcast` / `unicast_raw` / `multicast_raw` / `broadcast_raw` / `unicast_bidir` / `unicast_bidir_n1` / `tcp` / `tcp_bidir` |
| `dst_port` | uint16 | 必須 | 宛先ポート番号。サービス ID とは独立して指定します。 |
| `src_addr1` 〜 `src_addr8` | 文字列 | 条件付き | 通常は送信元 bind アドレスまたは受信側の送信元 IP フィルター。マルチキャストでは、送信側のグループ参加 NIC と `IP_MULTICAST_IF`、受信側の許可する送信元と NACK などの返送先。受信側は `dst_addrN` を省略した経路の参加 NIC にも使う。`unicast_bidir` では SENDER・RECEIVER ともに省略可能 (各役割の省略時動作は後述) |
| `dst_addr1` 〜 `dst_addr8` | 文字列 | 条件付き | unicast では送信先または受信側の bind アドレス。マルチキャストの受信側ではグループ参加に使う NIC。省略時は同じ番号の `src_addr` を使う。マルチキャストの送信側では使わない |
| `src_port` | uint16 | 省略可 | 送信者の送信元 bind ポート (0 = OS が自動選定)。証明書方式 (`auth = "cert"`) の片方向通信 (`unicast` / `multicast` / `broadcast` と各 RAW モード) の送信者では 0 以外の指定が必須 |
| `path_group1` 〜 `path_group8` | uint8 | 省略可 | 各経路の優先グループ番号 (1〜4、既定値 `1`)。番号が小さいほど優先度が高い。範囲外の値は設定エラー |
| `group_failback` | 時間幅文字列 | 省略可 | `inherit` | 上位グループの回復を判定するまでの正の有限時間。`inherit` は実効 `health_timeout` と同じ値を使用します。`0s` は拒否します |
| `health_interval` | 時間幅文字列 | 省略可 | `inherit` | グローバルの `udp_health_interval` または `tcp_health_interval` をサービス単位でオーバーライドします。正の有限値、`inherit`、`disabled` を指定できます。GROUP では実効値が正の時間幅であることが必要です |
| `health_timeout`  | 時間幅文字列 | 省略可 | `inherit` | グローバルの `udp_health_timeout` または `tcp_health_timeout` をサービス単位でオーバーライドします。正の有限値、`inherit`、`disabled` を指定できます。`0s` は拒否します。GROUP では実効値が正の時間幅で、`health_interval` の実効値より長いことが必要です |
| `pack_wait` | 時間幅文字列 | 省略可 | `0s` | パッキング待機時間。`0s` で即時送信します |
| `auth` | 文字列 | 省略可 | 認証・暗号方式。`"psk"` (既定値、事前共有鍵方式) または `"cert"` (証明書方式) |
| `encrypt_key` | 文字列 | 省略可 | `auth = "psk"` 時の AES-256-GCM 事前共有鍵。以下の 2 形式を受け付けます:<br>**① hex 鍵**: 256 ビット (32 バイト) を 64 文字の 16 進数文字列 (`0-9`、`a-f`、`A-F`) で指定<br>**② パスフレーズ**: 64 文字のうち 1 文字でも 16 進数でない文字がある場合、および 64 文字以外の 1 文字以上の文字列はパスフレーズとして SHA-256 で 32 バイト鍵に変換します。省略時は暗号化なし、`auth = "cert"` では設定エラー |

### 通信種別と項目の対応

全種別で指定できる項目は、`type`、`dst_port`、`src_port`、`pack_wait`、`health_interval`、`health_timeout`、`auth`、`encrypt_key`、証明書の 6 項目です。それ以外の項目を `-` の通信種別へ記載すると設定エラー (`POTR_CONFIG_ISSUE_NOT_APPLICABLE` / `POTR_ERR_INVALID_CONFIG`) になります。

Table: 通信種別ごとに使えるサービスの項目

| キー | unicast | unicast_raw | multicast | multicast_raw | broadcast | broadcast_raw | unicast_bidir | unicast_bidir_n1 | tcp | tcp_bidir | unicast_raw_group |
|---|---|---|---|---|---|---|---|---|---|---|---|
| `port`、`members` | - | - | - | - | - | - | - | - | - | - | 可 |
| `src_addrN` | 可 | 可 | 可 | 可 | 可 | 可 | 可 | - | 可 | 可 | - |
| `dst_addrN` | 可 | 可 | 可 | 可 | - | - | 可 | 可 | 可 | 可 | - |
| `multicast_group`、`ttl` | - | - | 可 | 可 | - | - | - | - | - | - | - |
| `broadcast_addr` | - | - | - | - | 可 | 可 | - | - | - | - | - |
| `max_peers` | - | - | 可 | 可 | 可 | 可 | - | 可 | - | - | 可 |
| `reconnect_interval`、`connect_timeout` | - | - | - | - | - | - | - | - | 可 | 可 | - |
| `path_groupN`、`group_failback` | 可 | - | 可 | - | 可 | - | 可 | 可 | 可 | 可 | - |
| `flow_control_capacity`、`flow_control_suppress_percent`、`flow_control_resume_percent`、`flow_control_request_interval`、`flow_control_request_lifetime` | 可 | - | 可 | - | 可 | - | 可 | 可 | 可 | 可 | - |
| `flow_control_excluded_receiver_count`、`flow_control_excluded_receiver_percent`、`flow_control_grace` | - | - | 可 | - | 可 | - | - | 可 | - | - | - |
| `flow_control_feedback_percent`、`flow_control_monitored_receiver_count` | - | - | 可 | - | 可 | - | - | - | - | - | - |
| `flow_control_receive_buffer_percent` | 可 | - | 可 | - | 可 | - | 可 | 可 | - | - | - |
| `udp_receive_buffer_size` | 可 | 可 | 可 | 可 | 可 | 可 | 可 | 可 | - | - | 可 |

注記: RAW の 1 対 N 種別 (`multicast_raw`、`broadcast_raw`) の `max_peers` (値域: `1` 〜 `2,147,483,647`、省略時 `1,024`) は、`auth = "cert"` 選択時の受信者証明書管理の上限数として使用します (`receiver_report` 自体は RAW では使用しません)。

### 参加者全員が送受信する構成 (GROUP)

公開している `type` の名前は、上の表の 11 種です (GROUP として `unicast_raw_group` を公開しています)。未実装の GROUP 種別名 (`multicast_raw_group`、`broadcast_raw_group`、`unicast_group`、`multicast_group`、`broadcast_group`、`tcp_group`) は設定が受け付けず、未知の `type` として値の誤り (`INVALID_VALUE`) になります。`port` と `members` は既知のキーで、適用先は GROUP だけです。GROUP 以外の 10 種に書くと、種別に合わない項目 (`NOT_APPLICABLE`) になります。設定ファイルと構造体の直接指定で、同じ矛盾を検出します。

`unicast_raw_group` の `max_peers` は、固定の相手と範囲の端局を合わせて、同時に区別できる相手の上限です。相手に自局は含みません。固定の相手だけで上限を超える設定は、設定エラーです。サービスを開くときは、自局を除いた固定のメンバーの数を `max_peers` と比べます。`potr_config_validate_file()` による検証では、どの局で使うかが分からないため、範囲のメンバーがあれば固定のメンバーの数、なければ固定のメンバーの数から 1 を引いた値を `max_peers` と比べます。例えば、固定のメンバーが 3 局で `max_peers` が 2 の設定は、範囲のメンバーがなければ受け入れ、範囲のメンバーがあれば拒否します。

`unicast_raw_group` のサイジング (`max_peers`、再送攻撃の検出の窓の許容逆転時間、認証失敗の停止基準と名簿の範囲の関係) は、[サイジングと設計パラメーター](sizing.md) を参照してください。

GROUP のサービスは、共通ポート `port` を 1 から 65535 で必須とします。UDP は送信元と宛先にこの番号を使い、TCP はこの番号で待ち受けます。`dst_port` または `src_port` が 0 でない場合は、種別に合わない項目 (`NOT_APPLICABLE`) です。`port` が 0 の場合は必須項目の不足 (`MISSING`) です。

`members` は、メンバー ID をキーとするオブジェクトです。キーは 1 以上 4294967295 以下の、先頭に 0 を付けない十進数です。値はオブジェクトで、経路ごとの固定 IPv4 アドレスまたは CIDR を `addr1` から `addr8` に書きます。範囲全体に 1 つの ID を割り当てます。証明書方式で期待する証明書名 (SAN の DNS 名または URI) は、任意の `cert_name` です。指定したメンバーは、`ca_file` による検証と `pinned_certs` との一致のどちらを満たした場合も、証明書の名前が `cert_name` と一致しなければ拒否します。省略したメンバーは、`ca_file` による検証ではサービスの `peer_names` で照合し、`pinned_certs` に一致した場合は名前を照合せずに受理します。このため、`pinned_certs` を使って `cert_name` を省略すると、登録済みの相手どうしは区別されません。登録済みの証明書を持つ相手は、どのメンバーとしても受理されます。メンバーと証明書を対応付けるには、`cert_name` を指定してください。マルチキャストとブロードキャストでも、共通宛先に加えて同じ書式の名簿が必要です。同じ経路上で 2 メンバーのアドレスや範囲が重なっても、そのことだけでは設定を拒否しません。

```json
"port": 12345,
"members": {
  "1": { "addr1": "192.0.2.1", "addr2": "198.51.100.1", "cert_name": "node1.example.org" },
  "2": { "addr1": "192.0.2.2", "addr2": "198.51.100.2" },
  "3": { "addr1": "192.0.2.128/25", "addr2": "198.51.100.128/25" }
}
```

構造体の直接指定では、`potr_service_def` の `port`、`members` (`potr_member_def` の配列)、`member_count` に同じ内容を渡します。`potr_member_def` の `addr` は経路 0 から 7 に対応し、未使用は `NULL` です。`cert_name` の省略は `NULL` です。ポインターは `potr_service_open()` と `potr_member_id_resolve()` の呼び出し中だけ参照し、porter は保持しません。

Table: GROUP の名簿が設定エラーになる条件

| 条件 | 誤りの扱い |
|---|---|
| `members` がオブジェクトでない | 型の不一致 (`TYPE_MISMATCH`) |
| 名簿が空 | 値の誤り (`INVALID_VALUE`) |
| キーが 1 以上の十進数でない、先頭に 0 がある、値がオブジェクトでない、未知のキー、アドレスが文字列でない、空文字列、解釈できないアドレス、`cert_name` が空または文字列でない | 値の誤り (`INVALID_VALUE`)。メンバー項目が不正 |
| メンバー ID が 0、ID が重複、経路のアドレスが 1 つもない、空の `cert_name` | 値の誤り (`INVALID_VALUE`)。名簿が不正 |
| 同じ経路のアドレスや範囲が重なる | 設定エラーにしない |

`health_interval` と `health_timeout` の実効値が正の時間幅でない場合と、`health_timeout` が `health_interval` 以下の場合の扱いは、「health_interval と health_timeout の関係」のとおりです。

`unicast_raw_group` の運用上の補足:

- **bind アドレスと再試行**: `potr_service_open()` / `potr_service_open_from_config()` に `bind_addrs` を渡さない場合、固定メンバーは名簿のアドレス、範囲メンバーはその範囲に含まれる自局 IPv4 アドレスへ bind します。範囲に含まれる自局アドレスが 2 つ以上ある場合 (HA 構成の実アドレスと仮想アドレスなど) は、`bind_addrs` を明示しないと open に失敗します。open 時点で自局にないアドレス (待機系の仮想アドレスなど) や NIC 欠落のある経路は、残りの経路だけで開き、通信記録へ残したうえで実効 `health_interval` ごとに bind を再試行します。
- **アドレスの持ち替え**: 範囲のアドレスは論理的な端局を表します。未解放のピア (FIN なし、監視期限内) で学んだアドレスからより新しいセッションが届いた場合は同じ `peer_id` を維持し、切断と接続を通知します。FIN 後や期限切れ後の切り替え、開始時刻が小さいセッションによる切り替えは新しい `peer_id` で通知します。
- **切断の後の送信**: 接続と切断の通知は、相手からの受信の状態だけを表します。監視の期限切れの後も、固定の相手への送信と PING を続け、未送信のデータも残します。証明書方式でも鍵を残して送り続けます。証明書方式で相手から FIN を受けた後だけは、鍵を確立し直すまで送れません (`POTR_ERR_DISCONNECTED`)。`potr_peer_disconnect()` は使えません (`POTR_ERR_UNSUPPORTED`)。
- **古いパケットの再送**: 切断した相手から受け取った最大の送出番号を時間では忘れず、それより大きい番号のパケットだけを受け入れます。FIN を受けた後は、実効 `health_timeout` の間、同じセッションのパケットを受け入れません。範囲の端局の記録は `max_peers` 件までで、足りなくなると古い順に捨てます。捨てた記録のセッションと、サービスを開き直す前に受けたセッションの古いパケットの再送は防げません。暗号化を無効にした構成では、番号を認証できないため、番号による判定を行いません。詳細は [セキュリティ レビュー](security-review.md) を参照してください。
- **時計が戻った場合**: セッションの新旧は `(開始時刻の秒, ナノ秒, 乱数 ID)` の辞書順で判定するため、時計が戻った直後に相手が再起動すると、前のセッションの切断から `health_timeout` が過ぎるまで旧セッションとして破棄され、その後に回復します。

### 経路の指定と連続性

経路番号 `N` は `1` から `8` の先頭ゼロなし十進数のみ有効です (`src_addr9` などの範囲外は `OUT_OF_RANGE`、`src_addr` や `src_addr01` は `UNKNOWN_KEY`)。経路を決めるキーは 1 から連続している必要があり、番号の飛びや、経路を決めるキーのない番号のアドレス・`path_groupN` は設定エラーです (`potr_service_open()` に構造体を直接渡す場合も全 8 経路を走査して同じ連続性を検査します)。

Table: 通信種別ごとの経路の指定

| 種別 | 経路を決めるキー | 経路ごとの必須 | 経路ごとの任意 | そのほかの必須 |
|---|---|---|---|---|
| `unicast`、`unicast_raw` | `src_addrN` | `src_addrN` と `dst_addrN` の両方 | `path_groupN` (`unicast` のみ) | `src_addr1` |
| `multicast`、`multicast_raw` | `src_addrN` | `src_addrN` | `dst_addrN`、`path_groupN` (`multicast` のみ) | `src_addr1`、`multicast_group` |
| `broadcast`、`broadcast_raw` | `src_addrN` | `src_addrN` | `path_groupN` (`broadcast` のみ) | `src_addr1` |
| `unicast_bidir` | `dst_addrN` | `dst_addrN` | `src_addrN`、`path_groupN` | 役割依存 (静的 RECEIVER は全経路で両アドレス必須、SENDER は `dst_addr1` 必須、動的 RECEIVER は経路 1 のみ許可) |
| `unicast_bidir_n1` | `dst_addrN` | `dst_addrN` | `path_groupN` | なし (`dst_addr1` 省略時は暗黙の経路 1 のみ使用) |
| `tcp`、`tcp_bidir` | `dst_addrN` | `dst_addrN` | `src_addrN`、`path_groupN` | `dst_addr1` |

### multicast 専用フィールド

Table: multicast 専用の設定項目

| キー | 型 | 必須 | 既定値 | 説明 |
|---|---|---|---|---|
| `multicast_group` | 文字列 | 必須 | — | マルチキャスト グループ IPv4 アドレス (`224.0.0.0` 〜 `239.255.255.255`) |
| `ttl` | uint8 | 省略可 | 1 | マルチキャスト送信 TTL (`1` 〜 `255`、`multicast` / `multicast_raw` の送信役全経路のソケットに適用。受信役では設定共有のため有効値を受け付けますがソケットへは設定しません。設定ファイルの `0` および他種別への指定は `POTR_ERR_INVALID_CONFIG`、構造体直接渡しの `0` は実効値 1 として扱います) |

### unicast_raw / multicast_raw / broadcast_raw (RAW モード)

RAW モードは通常モード (`unicast` / `multicast` / `broadcast`) と同一のアドレス・ポート フィールドを使用します。  
追加の専用フィールドはありません。

**通常モードとの差異**:

Table: 通常モードと RAW モードの機能比較

| 項目 | 通常モード | RAW モード |
|---|---|---|
| 再送制御 | NACK ベース再送あり | 再送なし |
| ギャップ検出時 | NACK を返送して欠落パケットを待機 | `reorder_timeout` (省略時は 10 ミリ秒) だけ待ち、届かない通番を飛ばす。欠落の位置で `POTR_EVENT_DISCONNECTED` と `POTR_EVENT_CONNECTED` を発行し、届いているデータを渡す |
| `potr_service_send` の動作 | `flags` 引数に従う (非ブロッキング / ブロッキング) | 常にブロッキング送信 (`POTR_SEND_BLOCKING` 相当) |
| 通番 (`seq_num`) | 再送制御・ウィンドウ管理に使用 | AES ノンス生成用のみ (再送制御には使用しない) |
| ヘルス チェック | `health_interval` / `health_timeout` に従う | 同左 (制限なし) |

RAW モードでもスライディング ウィンドウによる **順序整列** と **セッション管理** は有効です。  
RAW モードでは優先グループ (`path_group1` 〜 `path_group8`) とフロー制御の項目は種別に合わない項目として設定エラー (`POTR_ERR_INVALID_CONFIG`) になります (構造体を直接渡す場合の `path_group[i]` が `0` または `1` のときは既定値として許容し、`2` 以上は設定エラーになります)。

### unicast_bidir 専用フィールド

`unicast_bidir` は常に **1:1 双方向通信** です。SENDER・RECEIVER の双方が独立して送受信・NACK・ヘルス チェックを行います。

Table: unicast_bidir の送信元指定に応じた bind およびフィルター動作

| src 情報の指定 | SENDER の bind 動作 | RECEIVER の bind 動作 | 送信元フィルター |
|---|---|---|---|
| `src_addr1` + `src_port` 指定 | `src_addr1:src_port` で bind | `dst_addr1:dst_port` で bind | アドレス + ポート |
| `src_addr1` のみ指定 | `src_addr1:エフェメラル` で bind | `dst_addr1:dst_port` で bind | アドレスのみ |
| `src_addr1` 省略 (SENDER) | `INADDR_ANY:src_port` で bind (OS がアダプターを自動選択) | — | なし |
| `src_addr1` 省略 (RECEIVER) | — | `dst_addr1:dst_port` で bind し、最初の受信パケットから SENDER のアドレスを動的学習します。 | なし (学習後は学習アドレスから受信) |

Table: unicast_bidir 専用の設定項目

| キー | 型 | 必須 | 説明 |
|---|---|---|---|
| `src_addr1` | 文字列 | 省略可 | SENDER: 省略時は `INADDR_ANY` で bind し OS がアダプターを自動選択。RECEIVER: 省略時は SENDER アドレスを動的学習します。 |
| `src_port` | uint16 | 省略可 | SENDER の bind ポート。`0` または省略でエフェメラル ポートを使用し、RECEIVER がパケット受信後に動的学習します。 |
| `dst_addr1` | 文字列 | 条件付き | SENDER: 送信先アドレス。RECEIVER: bind アドレス。省略時は `INADDR_ANY` で bind します。 |
| `dst_port` | uint16 | 必須 | SENDER: 送信先ポート (RECEIVER の bind ポート) |

### unicast_bidir_n1 専用フィールド

`unicast_bidir_n1` は **N:1 双方向通信** です。サーバー (`POTR_ROLE_RECEIVER`) が複数クライアントを同時に受け入れます。クライアントは `unicast_bidir` (1:1) として接続します。

Table: unicast_bidir_n1 専用の設定項目

| キー | 型 | 必須 | 説明 |
|---|---|---|---|
| `dst_addr1` | 文字列 | 省略可 | サーバーの bind アドレス。省略時は `INADDR_ANY` で bind します。 |
| `dst_port` | uint16 | 必須 | サーバーの受信ポート |
| `src_port` | uint16 | 省略可 | 送信元ポート フィルター。`0` または省略でフィルターなし (全クライアント受け入れ) |
| `max_peers` | uint32 | 省略可 | 最大同時接続クライアント数。既定値は `1024` |

### tcp / tcp_bidir 専用フィールド

Table: tcp および tcp_bidir 専用の設定項目

| キー | 型 | 必須 | 既定値 | 説明 |
|---|---|---|---|---|
| `dst_addr1` | 文字列 | 必須 | — | SENDER: 接続先アドレス (ホスト名可)。RECEIVER: bind アドレス |
| `dst_port` | uint16 | 必須 | — | SENDER: 接続先ポート。RECEIVER: listen ポート |
| `src_addr1` | 文字列 | 省略可 | — | SENDER: ローカル bind アドレス (省略で自動選択)。RECEIVER: 接続元 IP フィルター (省略でフィルターなし) |
| `src_port` | uint16 | 省略可 | 0 | SENDER: ローカル bind ポート (`0` または省略でエフェメラル)。RECEIVER: 接続元ポート フィルター (`0` または省略でフィルターなし) |
| `reconnect_interval` | 時間幅文字列 | 省略可 | `5s` | SENDER の自動再接続間隔。正の有限値または `disabled` を指定できます。`disabled` で自動再接続を無効にします。RECEIVER では使用しません |
| `connect_timeout` | 時間幅文字列 | 省略可 | `10s` | SENDER の TCP 接続タイムアウト。正の有限値または `os-default` を指定できます。`os-default` は OS の接続待ち時間に任せ、porter の期限を設けません。`0s` は拒否します。RECEIVER では使用しません |

**tcp / tcp_bidir では誤りになるフィールド** (参照: 「通信種別と項目の対応」表)

`tcp` と `tcp_bidir` で次のフィールドを設定ファイルへ記述すると、`POTR_CONFIG_ISSUE_NOT_APPLICABLE` (`POTR_ERR_INVALID_CONFIG`) になります。

Table: TCP 通信で誤りになる他種別専用項目

| フィールド | 他の種別での用途 |
|---|---|
| `multicast_group`、`ttl` | マルチキャスト グループ / TTL |
| `broadcast_addr` | ブロードキャスト宛先 |
| `max_peers` | 1 対 N / N:1 の最大ピア数 |
| `flow_control_excluded_receiver_count`、`flow_control_excluded_receiver_percent`、`flow_control_grace` | 1 対 N / N:1 の除外設定 |
| `flow_control_feedback_percent`、`flow_control_monitored_receiver_count` | 1 対 N の監視設定 |
| `flow_control_receive_buffer_percent`、`udp_receive_buffer_size` | UDP 受信バッファー関連 |

### TCP マルチパス設定

`dst_addr1` 〜 `dst_addr8` (最大 8 エントリ) に接続先アドレスを設定すると、各エントリに対して独立した TCP 接続 (path) が確立されます。  
エントリが 1 つのみの場合は単一接続として動作します。

```jsonc
{
  "services": {
    // TCP の経路ごとに送信元と宛先を指定
    "1": {
      "type": "tcp",
      "dst_addr1": "192.168.1.10",
      "dst_addr2": "192.168.2.10",
      "dst_port": 5000,
      "src_addr1": "192.168.1.20",
      "src_addr2": "192.168.2.20"
    }
  }
}
```

#### SENDER の bind 動作 (src_addr1 / src_port の組み合わせ)

各 path[i] に独立して適用されます。

Table: TCP SENDER における送信元指定別の bind 動作

| `src_addr1` | `src_port` | `connect()` 前の `bind()` 動作 |
|---|---|---|
| 未指定 | `0` または省略 | `bind()` しない |
| 未指定 | 指定 | `INADDR_ANY:src_port` で bind |
| 指定 | `0` または省略 | `src_addr1:0` (エフェメラル ポート) で bind |
| 指定 | 指定 | `src_addr1:src_port` で bind |

#### RECEIVER の接続フィルター動作 (src_addr1 / src_port の組み合わせ)

各 path[i] の `accept()` 後に接続元を検証します。

Table: TCP RECEIVER における接続元検証動作

| `src_addr1` | `src_port` | フィルター動作 |
|---|---|---|
| 未指定 | `0` または省略 | 全接続を受理 |
| 未指定 | 指定 | 接続元ポートが一致する接続のみ受理 |
| 指定 | `0` または省略 | 接続元 IP が一致する接続のみ受理 |
| 指定 | 指定 | 接続元 IP・ポートの両方が一致する接続のみ受理 |

### broadcast 専用フィールド

Table: broadcast 専用の設定項目

| キー | 型 | 必須 | 説明 |
|---|---|---|---|
| `broadcast_addr` | 文字列 | 省略可 (`255.255.255.255`) | 送信者: 送信先ブロードキャスト アドレス (有効な IPv4 表記。例: `192.168.1.255`) |

`broadcast` 選択時のネットワーク負荷に関する注意事項は、後述の「broadcast (1:N 通信)」を参照してください。

### encrypt_key の詳細

`encrypt_key` を設定すると AES-256-GCM による暗号化・認証タグが有効になります。

Table: 暗号化鍵の指定形式と仕様

| 項目 | 説明 |
|---|---|
| **形式① hex 鍵** | 256 ビット鍵を 16 進数文字列 (64 文字、英数字) で記述します。 |
| **形式② パスフレーズ** | 64 文字 hex 以外の任意の文字列。SHA-256 ハッシュで 32 バイト鍵を自動導出します。 |
| 暗号化範囲 | DATA、PING、REPORT (受信報告)、KEY (グループ鍵配布)、FLOW_CONTROL パケットのペイロード部分を AES-256-GCM で暗号化します。ヘッダー 96 バイトは平文です。 |
| AAD | ヘッダー 96 バイト全体を追加認証データ (AAD) として使用するため、ヘッダー改ざんも検知します。 |
| 認証タグ (DATA) | 16 バイトの GCM 認証タグを暗号文末尾に付与します。実効ペイロードが `max_payload - 16` バイトに減少します。 |
| 認証タグ (その他) | PING / REPORT / KEY / FLOW_CONTROL はペイロード暗号文の末尾に 16 バイトの GCM 認証タグを付与します。NACK / REJECT / FIN / FIN_ACK は平文ペイロードが 0 バイトであり、AAD (ヘッダー 96B) に対して 16 バイトの GCM 認証タグのみを付与してヘッダー改ざんを検知します。 |
| 鍵の世代 | 同じセッションの中で 2^23 (8,388,608) パケットごとに HKDF-SHA-256 で世代鍵を更新します。世代の更新は利用側からは見えず、切断も起きません。 |
| 認証失敗の停止 | 認証タグの照合に失敗した回数が基準 (2^52 ÷ 局数、局数は 2 のべきに切り上げ) に達すると受信と送信を止めて切断します。局数が 65,536 を超え基準が 2^36 を下回る設定は設定エラーです。警告 (基準の 2^-16 倍から 2 倍ごと、最大 16 件) が出たら事前共有鍵の交換などを検討し、基準に達した後はサービスを開き直して復旧します。 |
| 暗号化無効時の制約 | `encrypt_enabled = 0` では認証タグを付けないため、送出番号と鍵の世代を認証できず、リプレイ対策も認証失敗の計数も行いません。 |
| 双方一致 | 送信者・受信者ともに同一の `encrypt_key` を設定する必要があります。 |
| 受信要件 | 暗号化が有効な受信側は `POTR_FLAG_ENCRYPTED` 付きパケットのみ受理します。平文パケット、およびタグ検証失敗パケットは破棄します。 |
| マルチキャスト | 受信者全員が同一の `encrypt_key` を持っていれば動作します。 |

#### ノンス構成

GCM ノンス (12 バイト) は以下の構成です。

```
[session_id: 4B NBO][tx_counter: 8B NBO]
```

Table: GCM ノンスのフィールド構成

| フィールド | バイト | 内容 |
|---|---|---|
| `session_id` | 4 | 送信元の自セッション ID (ネットワーク バイト オーダー) |
| `tx_counter` | 8 | セッションごとの送出番号の下位 8 バイト (ネットワーク バイト オーダー)。上位 4 バイトはヘッダーの `tx_counter_high` に置き、送出ごとに 1 増える |

各パケット種別の flags 値 (例):

Table: パケット種別別の flags 値一覧

| パケット種別 | flags (16 進) |
|---|---|
| DATA (暗号化あり) | `0x0021` (DATA \| ENCRYPTED) |
| PING (暗号化あり) | `0x0024` (PING \| ENCRYPTED) |
| NACK (暗号化あり) | `0x0022` (NACK \| ENCRYPTED) |
| REJECT (暗号化あり) | `0x0028` (REJECT \| ENCRYPTED) |
| FIN (暗号化あり) | `0x0030` (FIN \| ENCRYPTED) |
| FIN_ACK (暗号化あり) | `0x00A0` (FIN_ACK \| ENCRYPTED) |
| REPORT (暗号化あり) | `0x0120` (REPORT \| ENCRYPTED) |
| HANDSHAKE | `0x0200` (HANDSHAKE) |
| KEY (暗号化あり) | `0x0420` (KEY \| ENCRYPTED) |

### 証明書方式 (auth = "cert")

`auth` に `"cert"` を指定すると、事前共有鍵 (`encrypt_key`) ではなく X.509 証明書による相互認証と、TLS 1.3 (TCP) / DTLS 1.2 (UDP) のハンドシェイクで確立した鍵による通信保護を行います。証明書方式では暗号化が必須となり、平文の通信は受理しません。

Table: 証明書方式のサービス設定項目

| キー | 型 | 必須 | 既定値 | 説明 |
|---|---|---|---|---|
| `auth` | 文字列 | 省略可 | `"psk"` | `"psk"` (事前共有鍵方式) または `"cert"` (証明書方式) |
| `cert_file` | 文字列 | `auth = "cert"` で必須 | — | 自端の証明書ファイル (PEM 形式) |
| `key_file` | 文字列 | `auth = "cert"` で必須 | — | 自端の秘密鍵ファイル (PEM 形式) |
| `ca_file` | 文字列 | 条件付き必須 | — | 信頼する CA の証明書ファイル (PEM 形式、複数可) |
| `pinned_certs` | 文字列の配列 | 条件付き必須 | — | 直接登録する相手の証明書ファイル (PEM 形式のパス配列) |
| `crl_file` | 文字列 | 省略可 | — | 失効リスト ファイル (PEM 形式) |
| `peer_names` | 文字列の配列 | `ca_file` 指定時必須 | — | CA で検証する相手の名前。証明書の SAN の DNS 名または URI と照合する |

`ca_file` と `pinned_certs` は少なくとも一方の指定が必要です。`ca_file` を指定した場合、`peer_names` は必須であり、省略すると設定エラーになります。  
証明書、秘密鍵、CA、CRL、`pinned_certs` の各ファイルは、`potr_service_open()` / `potr_service_open_from_config()` 時に `cplat_fopen()` (`"rb"`) でファイルごとに 1 回だけ開いて読み込みます。読み取り前に stdio のバッファリングを無効化し、`fread()` の各回で `ferror()` を確認しながら内容を OpenSSL の保護メモリ BIO (`BIO_s_secmem()`) へ蓄積し、ファイルを閉じてチャンクを消去した後で同じメモリ BIO から PEM を解析します。ファイル全体の PEM ブロックの開始・終了およびラベル名を検査し、空ファイル、閉じていないブロック、壊れたブロック、暗号化秘密鍵 (パスフレーズの対話入力は行いません) を拒否します。証明書チェーンの先頭は自端証明書、後続は中間証明書として保持し、CA と CRL は全ブロックを信頼ストアへ登録します。開けない場合・読み取り失敗は `POTR_ERR_IO`、形式不正や鍵不一致は `POTR_ERR_INVALID_CONFIG`、確保失敗 (`ERR_R_MALLOC_FAILURE` を含むキューのエラーを含む) は `POTR_ERR_OUT_OF_MEMORY`、未分類の OpenSSL 内部エラーは `POTR_ERR_UNKNOWN` を返します。証明書や CRL を更新して反映するには、サービスを開き直す必要があります。

証明書方式では、全通信種別で両端が互いの証明書を検証するため、受信者も `cert_file` と `key_file` を持ちます。また、返送経路を使ってハンドシェイクを行うため、片方向通信および RAW モードでも返送経路を前提とします。片方向通信 (`unicast`、`multicast`、`broadcast` と各 RAW モード) の送信者では、受信者が送信者のユニキャスト アドレスとポートに対してハンドシェイクを開始するため、`src_port` を 0 以外に固定する必要があります (`src_port = 0` または省略は設定エラー)。

相手の証明書の検証に失敗した場合、その相手との通信を確立せずに理由をログへ記録して再試行します。UDP で実効 `health_interval` が `disabled` の場合も、認証の再試行は UDP の既定の監視間隔 (3 秒) で行います。

`potr_service_open()` へ直接渡す `potr_service_def` では、次のメンバーで同じ設定を指定します (構造体を 0 で初期化した場合は `POTR_AUTH_PSK` となり、事前共有鍵方式として動作します)。

Table: 証明書方式の設定を渡す `potr_service_def` のメンバー

| メンバー | 型 | 対応するキー |
|---|---|---|
| `auth` | `potr_auth` (`POTR_AUTH_PSK = 0`、`POTR_AUTH_CERT = 1`) | `auth` |
| `cert_file`、`key_file`、`ca_file`、`crl_file` | `const char *` | 同名のキー (`crl_file` 省略時は `NULL`) |
| `pinned_certs`、`pinned_cert_count` | `const char *const *`、`size_t` | `pinned_certs` |
| `peer_names`、`peer_name_count` | `const char *const *`、`size_t` | `peer_names` (`ca_file` 指定時は 1 以上) |

これらのポインターおよび配列内の文字列は `potr_service_open()` の呼び出し中だけ参照し、porter は保持しません。

#### 証明書方式に必要な max_payload

証明書方式を UDP の通信種別で使う場合は、`max_payload` を 256 バイト以上にする必要があります。256 バイト未満は、制約の設定エラー (`CONSTRAINT` / `POTR_ERR_INVALID_CONFIG`) です。OpenSSL が、DTLS の 1 個のデータグラムに 256 バイト以上を必要とするためです。  
TCP の通信種別と、事前共有鍵方式には、この下限はありません。

`max_payload` が 256 バイト以上でも、自局の NIC の MTU が 380 バイト未満の場合は、送る大きさが 256 バイトに届かず、鍵を確立できません。サービスは開きますが、診断出力に `certificate handshake cannot be completed` を含む警告を出します。

256 バイトは、鍵を確立できる最小値であり、推奨する値ではありません。証明書の鎖が長い場合も鍵を確立できますが、ハンドシェイクのパケットの数が増えます。例えば、3 枚の証明書 (合計で約 3,300 バイト) は、1,376 バイトでは 3 個、256 バイトでは約 15 個のパケットに分かれます。1 個でも欠落すると送り直すため、欠落のある経路では、確立に時間がかかります。

ハンドシェイクのパケットのペイロードは、`max_payload` が 1,376 バイトより大きい場合も、1,376 バイト以下にします。両端の `max_payload` が異なっていても、鍵を確立できます。

### アドレスの指定形式と DNS 解決

`src_addr1` 〜 `src_addr8`、`dst_addr1` 〜 `dst_addr8` には以下のいずれかを指定できます。

- **IPv4 アドレス** (例: `192.168.1.10`)
- **DNS で解決できるホスト名** (例: `receiver.local`)

#### DNS 解決のポリシー

Table: DNS 解決のポリシー仕様

| 項目 | 仕様 |
|---|---|
| 解決タイミング | `potr_service_open_from_config()` / `potr_service_open()` 呼び出し時に 1 回のみ解決します。 |
| 再解決 | プロセス生存中は再解決しません。DNS 更新後に接続できなくなった場合はプロセスを再起動します。 |
| 複数アドレス返却時 | 仕様上未定義。実装上は先頭アドレスを採用します。 |
| IPv6 | 非対応 |

## 通信種別ごとのソケット動作

### unicast (1:1 通信)

```mermaid
sequenceDiagram
    autonumber
    participant S as 送信者<br>src_addr:src_port
    participant R as 受信者<br>dst_addr:dst_port

    Note over S: bind(src_addr1, src_port)<br>src_port=0 → OS 自動選定
    Note over R: bind(dst_addr1, dst_port)

    S->>R: sendto(dst_addr1, dst_port)<br>DATA / PING / FIN
    R->>S: sendto(src_addr1, src_port)<br>NACK (NACK 送信元は dst_addr1:dst_port)
```

Figure: unicast のソケット bind / sendto

Table: unicast (1:1) のソケット動作仕様

| | 送信者 | 受信者 |
|---|---|---|
| bind アドレス | `src_addr1` | `dst_addr1` |
| bind ポート | `src_port` (0 = OS 自動) | `dst_port` |
| 送信先 | `dst_addr1:dst_port` | — |
| 送信元フィルター | — | `src_addr1` |

受信者は `dst_addr1` でソケットを bind するため、`dst_addr1` は当該ホストの NIC に割り当てられているアドレスでなければなりません。

### unicast_bidir

#### 1:1 モード

```mermaid
sequenceDiagram
    autonumber
    participant A as Side A<br>(POTR_ROLE_SENDER)<br>src_addr=A, src_port=PA
    participant B as Side B<br>(POTR_ROLE_RECEIVER)<br>dst_addr=B, dst_port=PB

    Note over A: bind(src_addr1=A, src_port=PA または 0)
    Note over B: bind(dst_addr1=B, dst_port=PB)

    A->>B: sendto(dst_addr1=B, dst_port=PB)<br>DATA / PING 要求 / PING 応答 / NACK / REJECT
    B->>A: sendto(dst_addr1=A, learned or configured port)<br>DATA / PING 要求 / PING 応答 / NACK / REJECT
```

Figure: unicast_bidir 1:1 のソケット bind / sendto

Table: unicast_bidir (1:1) のソケット動作仕様

| | Side A (SENDER) | Side B (RECEIVER) |
|---|---|---|
| bind アドレス | `src_addr1` | `dst_addr1` |
| bind ポート | `src_port` (省略可、`0` でエフェメラル) | `dst_port` |
| 送信先アドレス | `dst_addr1` | `src_addr1` (省略時は最初の受信パケットから動的学習) |
| 送信先ポート | `dst_port` | `src_port` (`0` / 省略時は受信した送信元ポートを動的学習) |
| 送信元フィルター | — | `src_addr1` 指定時はアドレスを照合。省略時は動的学習後に学習済みアドレスを照合 |

#### N:1 モード (unicast_bidir_n1)

```mermaid
sequenceDiagram
    autonumber
    participant CA as Client A<br>(unicast_bidir 1:1)
    participant CB as Client B<br>(unicast_bidir 1:1)
    participant S as Server<br>(unicast_bidir_n1<br>POTR_ROLE_RECEIVER)

    Note over S: bind(dst_addr1, dst_port)<br>dst_addr 省略時は INADDR_ANY
    Note over CA: unicast_bidir クライアント
    Note over CB: unicast_bidir クライアント

    CA->>S: sendto(server dst_addr1, dst_port)<br>DATA / PING / NACK / REJECT
    CB->>S: sendto(server dst_addr1, dst_port)<br>DATA / PING / NACK / REJECT
    S->>CA: sendto(recvfrom で学習した送信元)<br>DATA / PING / NACK / REJECT
    S->>CB: sendto(recvfrom で学習した送信元)<br>DATA / PING / NACK / REJECT
```

Figure: unicast_bidir_n1 のソケット bind / sendto

Table: unicast_bidir_n1 (N:1) のソケット動作仕様

| | N:1 サーバー (unicast_bidir_n1) | クライアント (unicast_bidir) |
|---|---|---|
| bind アドレス | `dst_addr1` (省略時 `INADDR_ANY`) | `src_addr1` |
| bind ポート | `dst_port` | `src_port` (省略可) |
| 送信先 | `recvfrom` で学習した各ピアの送信元 | `dst_addr1:dst_port` |
| 送信元フィルター | `src_port` 指定時のみポートで照合 | — |
| 最大接続数 | `max_peers` | — |

`encrypt_key` を設定した N:1 サーバーは、`POTR_FLAG_ENCRYPTED` の確認と GCM タグ検証を新規 peer 確保より前に行います。認証失敗パケットは `max_peers` を消費しません。

### multicast (1:N 通信)

```mermaid
sequenceDiagram
    autonumber
    participant S as 送信者<br>src_addr
    participant RA as 受信者 A<br>dst_addr_A
    participant RB as 受信者 B<br>dst_addr_B

    Note over S: bind(INADDR_ANY, src_port)<br>IP_MULTICAST_IF = src_addr1<br>グループ参加: src_addr1
    Note over RA: bind(INADDR_ANY, dst_port)<br>グループ参加: dst_addr_A (省略時 src_addr_A)
    Note over RB: bind(INADDR_ANY, dst_port)<br>グループ参加: dst_addr_B (省略時 src_addr_B)

    S->>RA: sendto(multicast_group, dst_port)<br>DATA / PING
    S->>RB: sendto(multicast_group, dst_port)<br>DATA / PING
    RA->>S: sendto(src_addr1, src_port)<br>NACK (全パスからユニキャスト)
```

Figure: multicast のソケット bind / sendto

Table: multicast (1:N) のソケット動作仕様

| | 送信者 | 受信者 |
|---|---|---|
| bind アドレス | `INADDR_ANY` | `INADDR_ANY` |
| bind ポート | `src_port` (0 = OS 自動) | `dst_port` |
| マルチキャスト設定 | `IP_MULTICAST_IF = src_addrN` <br>グループ参加: `src_addrN` | グループ参加: `dst_addrN` (省略時 `src_addrN`) |
| 送信先 | `multicast_group:dst_port` | — |
| 送信元フィルター | — | `src_addrN` |
| NACK の返送先 | — | `src_addrN` |

送信側と受信側が別のホストにある場合は、`src_addrN` に送信側のアドレスを、`dst_addrN` に受信側の参加 NIC を指定します。次の例は、送信側 `192.168.1.10`、受信側の NIC `192.168.1.20` です。

```jsonc
"2002": {
  "type": "multicast",
  "src_addr1": "192.168.1.10",
  "dst_addr1": "192.168.1.20",
  "dst_port": 6002,
  "multicast_group": "239.0.0.2"
}
```

### broadcast (1:N 通信)

Table: broadcast (1:N) のソケット動作仕様

| | 送信者 | 受信者 |
|---|---|---|
| bind アドレス | `src_addr1` | `INADDR_ANY` |
| bind ポート | `src_port` (0 = OS 自動) | `dst_port` |
| ソケット オプション | `SO_BROADCAST` 有効 | `SO_BROADCAST` 有効 |
| 送信先 | `broadcast_addr:dst_port` | — |
| 送信元フィルター | — | `src_addr1` |

> [!WARNING]
> 同一セグメント内の 1:N 配信であっても、原則として `broadcast` (`broadcast_raw`) ではなく `multicast` (`multicast_raw`) の使用を推奨します。  
> IPv4 ブロードキャストは L2 スイッチによって同一セグメント内の全ポートへ無条件にフラッディングされ、各機器の NIC もフレームを受信して OS へ割り込みで引き上げます。  
> そのため、大きなトラフィックを送信すると、porter を利用していない機器でもポート未待ち受けとして破棄するまでの受信処理負荷が発生します。  
> 特に、NTP サーバーや、PLC、センサー、プリンター、ネットワーク カメラなどの組み込み・周辺機器のように、汎用サーバー以外の専用機は CPU 性能や受信バッファー容量が小さいことが多く、大量のブロードキャスト パケットによってバッファーあふれによるパケット欠落や応答遅延など、本来の送受信動作に支障をきたす懸念があります。  
> マルチキャストであれば、該当グループに参加していない機器は NIC のハードウェア フィルターでフレームを破棄できるため、CPU やプロトコル スタックへの受信負荷を抑えられます。  
> さらに、経路上の L2 スイッチで IGMP スヌーピングを有効にしておくと、非参加ポートへの転送自体も抑えられます (IGMP スヌーピングが無効な環境では、スイッチ側で全ポートへフラッディングされるためリンク帯域は消費されます)。  
> ブロードキャストは、トラフィック量が小さい場合や、ネットワーク機器の制約でマルチキャストを利用できない場合に限定して使用してください。

### tcp / tcp_bidir (TCP 接続)

```mermaid
sequenceDiagram
    autonumber
    participant S as SENDER<br>(TCP クライアント)
    participant R as RECEIVER<br>(TCP サーバー)

    Note over R: bind(dst_addr1, dst_port)<br>listen()
    Note over S: connect(dst_addr1, dst_port)
    S->>R: TCP 3way handshake
    Note over R: accept() → 接続ソケット取得
```

Figure: tcp のソケット connect / accept

Table: TCP および TCP_BIDIR のソケット動作仕様

| | SENDER | RECEIVER |
|---|---|---|
| ソケット種別 | `SOCK_STREAM` | `SOCK_STREAM` |
| 動作 | `connect(dst_addr1, dst_port)` | `bind(dst_addr1, dst_port)` → `listen()` → `accept()` |
| listen ソケット | なし | あり (接続待機専用) |
| 接続ソケット | `connect()` の fd | `accept()` の fd |

RECEIVER が先に `potr_service_open_from_config()` / `potr_service_open()` を呼び出して `listen()` に入っている必要があります。  
TCP の通信種別は 1:1 のみを提供するため、複数の相手と通信する場合は相手ごとにサービスを定義します。  
UDP と TCP の使い分けは、[通信種別 (transport) 機能仕様](functional-spec/transport.md) の「選択の指針」を参照してください。

## 送信元フィルタリング

受信スレッドは通信種別とモードに応じて送信元を検査します。

- `unicast` / `broadcast`: `src_addr1` を用いて送信元 IP アドレスを照合します
- `multicast` / `multicast_raw`: `src_addrN` を用いて送信元 IP アドレスを照合します。照合はグループ参加 NIC とは独立しています
- `unicast_bidir` (src_addr1 指定): `src_addr1` で送信元 IP アドレスを照合します
- `unicast_bidir` (src_addr1 省略・RECEIVER 動的学習): 学習前は全パケットを受理、学習後は学習済みアドレスから受信します。セッション追跡により 1:1 が保証されます
- `unicast_bidir_n1`: `src_addr1` は照合しません。`src_port` が 0 以外のときのみ送信元ポートを照合します

マルチキャスト (`multicast` と `multicast_raw`) の受信側は、送信元の照合に `src_addrN` を使います。グループ参加に使う NIC は `dst_addrN` で、省略した経路は `src_addrN` で参加します。NACK、受信報告、証明書認証の返送先も `src_addrN` です。

経路は 1 から順に列挙し、`src_addrN` が空の最初の経路で列挙を終えます。`src_addrN` がなく `dst_addrN` だけがある経路は使いません。この規則は、ほかの UDP 通信種別の経路の列挙と同じです。

一致しないパケットはアプリケーション層で破棄します。

### 1:1 モードと N:1 モードの使い分け

Table: 用途別の推奨通信種別

| 用途 | 推奨する type |
|---|---|
| 双方向 1:1 通信 (相手アドレス既知) | `unicast_bidir` (src_addr1 あり) |
| RECEIVER が SENDER のアドレスを事前に知らない 1:1 | `unicast_bidir` (RECEIVER 側 src_addr1 省略) |
| 複数クライアントを同時に受け入れる N:1 サーバー | `unicast_bidir_n1` |

## マルチパスと優先グループ設定

最大 8 経路 (`src_addr1` 〜 `src_addr8`、`dst_addr1` 〜 `dst_addr8`) を設定できます。  
各経路は独立したソケットを持ち、`path_group1` 〜 `path_group8` によって優先グループ番号 (1〜4、既定値 1) に割り当てられます。番号が小さいほど優先度が高く、送信者は到達可能な最上位グループの経路だけに DATA と再送パケットを送ります。すべての経路が同じグループ (または `path_group` 省略) の場合は、全経路へ同時に送信されます。

```jsonc
// マルチパスと優先グループ設定の例
{
  "services": {
    "1001": {
      "type": "unicast",
      "src_addr1": "192.168.1.20",
      "dst_addr1": "192.168.1.10",
      "path_group1": 1,
      "src_addr2": "10.0.0.20",
      "dst_addr2": "10.0.0.10",
      "path_group2": 2,
      "src_addr3": "172.16.0.20",
      "dst_addr3": "172.16.0.10",
      "path_group3": 2,
      "group_failback": "5s",
      "dst_port": 5001
    }
  }
}
```

PING、ハンドシェイク、鍵配布、FIN、FIN_ACK は、待機グループの監視や制御のため全グループの全経路へ送出します。また、グループ番号に欠番がある構成 (グループ 1 とグループ 3 のみなど) も受け付け、経路のないグループは選択対象から外します。

## 設定エラーの条件

次のいずれかに該当する場合、`potr_service_open_from_config()`、`potr_service_get_type()`、`potr_config_validate_file()`、および `potr_service_open()` は設定エラーとして `POTR_ERR_INVALID_CONFIG` (ファイルを開けない場合や読み取りの `ferror()` が真の場合、名前解決・ソケット失敗時は `POTR_ERR_IO`) を返します。なお、`potr_service_open()` などの API の呼び出し方の誤り (NULL 引数、未定義の役割、役割とコールバックの組み合わせ、未定義フラグ等) は `POTR_ERR_INVALID_ARGUMENT` を返します。  
表の GROUP の条件は、`unicast_raw_group` などの GROUP 種別に適用します。GROUP 以外の 10 種では、`port` と `members` は種別に合わない項目です。

Table: 主な設定エラーの条件一覧

| 区分 | 誤りの種別 / 内容 |
|---|---|
| 構文と NUL (`SYNTAX`) | JSONC の構文誤り、生の NUL バイト、文字列内の `\u0000` (1 件報告して打ち切り) |
| 知らないキー (`UNKNOWN_KEY`) | `root` / `global` / `services` 各要素の未定義キー、経路キーの非数字・先頭ゼロ付き名 (`src_addr`、`src_addr01`) |
| 重複キー (`DUPLICATE_KEY`) | 同一オブジェクト内の同名キー重複 (2 つ目以降を報告。重複サービス ID は本文を検査しません) |
| サービス ID (`INVALID_SERVICE_ID`) | 正規の符号付き 64 ビット十進表記以外 (`"010"`、`"+1"`、`" 1"`、`"-0"`、範囲外) |
| 型の不一致 (`TYPE_MISMATCH`) | 数値項目への真偽値・小数・非整数指数表記等、文字列項目への数値等、配列項目への非配列等 |
| 値の誤り (`INVALID_VALUE`) | 未知の `type` / `auth`、解釈できない数値文字列、空文字列、不正な IPv4 表記、経路の番号飛び・対象外キー。GROUP の名簿が空、メンバー項目が不正、メンバー ID が 0 または重複、経路アドレスがない、空の `cert_name` |
| 値域の誤り (`OUT_OF_RANGE`) | 型・項目・待機の時間の上下限外、`4294967295`、`src_addr` 等の 63 byte 超過、`src_addr9` 等の経路番号範囲外 |
| 対象外項目 (`NOT_APPLICABLE`) | 通信種別または認証方式 (`auth`) と合わない項目 (`ca_file` なしの `crl_file` / `peer_names`、RAW の `path_groupN >= 2`)。GROUP 以外の 10 種への `port` / `members`。GROUP で 0 でない `dst_port` / `src_port` |
| 必須項目不足 (`MISSING`) | `type`、`dst_port`、経路ごとの必須アドレス、`multicast_group`、証明書方式の必須ファイル/`peer_names` の欠如。GROUP の `port` が 0 |
| 制約・役割依存 (`CONSTRAINT`) | `max_message_size < max_payload`、フロー制御の実効しきい値・周期・容量余裕、容量を指定した `multicast`/`broadcast` 受信側で実効 `health_interval` が正値でないこと、静的/動的 `unicast_bidir`、証明書方式片方向送信者の `src_port == 0`、UDP の証明書方式で `max_payload < 256`。GROUP で実効 `health_interval` または `health_timeout` が正の時間幅でないこと、`health_timeout` が `health_interval` 以下であること |
| 鍵導出失敗 (`KEY_DERIVATION`) | `encrypt_key` のパスフレーズからの鍵導出失敗 (鍵領域は消去し、値自体はトレースへ出しません) |
| 認証ファイルの読み込み | ファイルを開けない・バッファリング設定失敗・`ferror()` が真の場合は `POTR_ERR_IO`、確保失敗またはエラー キュー内の `ERR_R_MALLOC_FAILURE` は `POTR_ERR_OUT_OF_MEMORY`、PEM 形式不正・空ファイル・暗号化秘密鍵・秘密鍵不一致は `POTR_ERR_INVALID_CONFIG`、未分類の OpenSSL 内部エラーは `POTR_ERR_UNKNOWN` |

## 設定の確認 (porter-config-check)

`porter-config-check` は、サービスを開かずに設定ファイルを検証する確認用コマンド (`prod/cbin/porter-config-check`) です。  
設定ファイルは 1 回だけ読み取り・解析し、検証結果、サービス ID ごとの件数、全体の要約を同じ解析結果から出力します。

```text
porter-config-check [-h] [--check-files] [--role ROLE] config_path
```

Table: `porter-config-check` の引数とオプション

| 引数・オプション | 意味 |
|---|---|
| `config_path` | 検証する設定ファイルのパス (必須の位置引数) |
| `--check-files` | 証明書方式の認証のファイル (`cert_file`、`key_file`、`ca_file`、`crl_file`、`pinned_certs` の各要素) が存在し、通常ファイルとして読み取れることも確認します |
| `--role ROLE` | 役割依存の条件を検査する対象を `sender`、`receiver`、`all` から指定します。既定は `all` です。`all` は送信側、受信側、参加者 (`POTR_CONFIG_ROLE_MEMBER` を含む `POTR_CONFIG_ROLE_ALL`) の条件を検査します。`member` という文字列は受け付けません |
| `-h`、`--help` | 使い方を標準出力へ出して終了コード 0 で終了します |

`--check-files` の相対パスはコマンドの作業ディレクトリから解決します。サービスを開く処理も設定ファイルに書かれたパスのまま開くため、確認はサービスのプロセスと同じ作業ディレクトリで実行してください。

### 出力の書式

検証結果 (誤りの行、サービスごとの行、要約の行) は標準出力へ、実行の失敗の診断 (`エラー: ...`) は標準エラー出力へ出します ([共通コーディング規範](../../general/docs/coding-guideline.md) の「プロセスの終了コード」に従います)。

```text
<config_path>:<line>:<column>: error: syntax: <message>
<config_path>: error: <kind>: <key_path>: <message> [expected: <expected>]
<config_path>: service <ID>: OK
<config_path>: service <ID>: <N> error(s)
<config_path>: OK (<S> service(s))
<config_path>: <N> error(s)
```

`<kind>` には、`unknown-key`、`duplicate-key`、`service-id`、`type`、`value`、`range`、`not-applicable`、`missing`、`constraint`、`key-derivation`、`file` (`--check-files` の誤り) のいずれかが入ります。  
`<key_path>` が空 (ルートの誤り) の場合は `/` を出力し、期待する範囲がない場合は `[expected: ...]` を省きます。`<config_path>`、`<key_path>`、および認証ファイルのパスに含まれる制御文字 (0x00 〜 0x1F、0x7F) と `\` は、`\xHH` (`\` は `\\`) で出力します。ルートの構造に誤りがある場合はサービスごとの行を出しません。

### 終了コード

終了コードは、実行失敗を最優先に判定したうえで、設定の誤りの有無で決定します。

Table: `porter-config-check` の終了コード

| 終了コード | 意味 |
|---|---|
| `0` | 誤りがありません (`-h` / `--help` の表示成功を含みます) |
| `1` | 実行の失敗 (引数の誤り、ファイルを開けない、読み取りの失敗、メモリ不足、出力の書き込み・フラッシュの失敗) |
| `2` | 設定の誤りが 1 件以上あります (構文の誤り、`--check-files` の誤りを含みます) |

## サンプル設定ファイル

```jsonc
// サンプル設定の例
{
  "global": {
    "window_size": 64,
    "max_payload": 1376,
    "udp_health_interval": "3s",
    "udp_health_timeout": "10s"
  },
  "services": {
    "1001": {
      "type": "unicast",
      "src_addr1": "192.168.1.20",
      "dst_addr1": "192.168.1.10",
      "dst_port": 5001
    },
    "1002": {
      "type": "unicast",
      "src_addr1": "sender.local",
      "dst_addr1": "receiver.local",
      "dst_port": 5002
    },
    "2001": {
      "type": "multicast",
      "src_addr1": "192.168.1.20",
      "dst_port": 6001,
      "multicast_group": "239.0.0.1",
      "ttl": 1
    },
    "3001": {
      "type": "broadcast",
      "src_addr1": "192.168.1.20",
      "dst_port": 7001,
      "broadcast_addr": "192.168.1.255"
    },
    "1021": {
      "type": "unicast_raw",
      "src_addr1": "127.0.0.1",
      "dst_addr1": "127.0.0.1",
      "dst_port": 5021
    },
    "2021": {
      "type": "multicast_raw",
      "src_addr1": "127.0.0.1",
      "dst_port": 6021,
      "multicast_group": "239.0.0.21",
      "ttl": 1
    },
    "1010": {
      "type": "unicast",
      "src_addr1": "192.168.1.20",
      "dst_addr1": "192.168.1.10",
      "dst_port": 5010,
      "encrypt_key": "0a1b2c3d4e5f6a7b8c9d0e1f2a3b4c5d6e7f0a1b2c3d4e5f6a7b8c9d0e1f2a3b"
    },
    "4020": {
      "type": "unicast_bidir",
      "src_addr1": "127.0.0.1",
      "src_port": 9020,
      "dst_addr1": "127.0.0.1",
      "dst_port": 9021
    },
    "4021": {
      "type": "unicast_bidir",
      "src_addr1": "127.0.0.1",
      "src_port": 9021,
      "dst_addr1": "127.0.0.1",
      "dst_port": 9020
    },
    "4050": {
      "type": "unicast_bidir_n1",
      "dst_addr1": "0.0.0.0",
      "dst_port": 9050,
      "max_peers": 256
    },
    "4051": {
      "type": "unicast_bidir_n1",
      "src_port": 19050,
      "dst_addr1": "192.168.1.10",
      "dst_port": 9051,
      "max_peers": 64
    },
    "4052": {
      "type": "unicast_bidir",
      "src_addr1": "192.168.1.20",
      "src_port": 19050,
      "dst_addr1": "192.168.1.10",
      "dst_port": 9051
    },
    "4031": {
      "type": "unicast_bidir",
      "src_addr1": "192.168.1.10",
      "src_port": 9031,
      "dst_addr1": "192.168.1.20",
      "dst_port": 9031,
      "encrypt_key": "mysecretphrase"
    },
    "5001": {
      "type": "tcp",
      "dst_addr1": "127.0.0.1",
      "dst_port": 9001
    },
    "5002": {
      "type": "tcp",
      "dst_addr1": "192.168.1.100",
      "dst_port": 9002,
      "reconnect_interval": "5s",
      "connect_timeout": "10s"
    },
    "5003": {
      "type": "tcp",
      "dst_addr1": "192.168.1.100",
      "dst_port": 9003,
      "encrypt_key": "mysecretphrase"
    },
    "5004": {
      "type": "tcp",
      "dst_addr1": "192.168.1.100",
      "dst_port": 9004,
      "reconnect_interval": "disabled"
    },
    "5010": {
      "type": "tcp_bidir",
      "dst_addr1": "192.168.1.100",
      "dst_port": 9010,
      "reconnect_interval": "5s",
      "connect_timeout": "10s"
    }
  }
}
```

## トレース設定ファイル

porter の通信記録 (トレース) 機能は、送受信と受信検証の結果をバイナリで記録し、障害発生後に経路、再送、破棄の理由を調べられるようにします。  
トレースは既定で無効です。有効にするには、サービス設定ファイルと同じディレクトリに専用のトレース設定ファイルを配置し、記録するサービスの項目を書きます。

### トレース設定ファイル名の規則

トレース設定ファイル名は、サービス設定ファイル名の末尾から `.json` または `.jsonc` を取り除き、`.trace.jsonc` を付けた名前です。  
末尾の比較では、どちらの OS でも大文字と小文字を区別しません。

Table: トレース設定ファイル名の例

| サービス設定ファイル名 | トレース設定ファイル名 |
|---|---|
| `east.json`、`east.jsonc` | `east.trace.jsonc` |
| `EAST.JSON` | `EAST.trace.jsonc` |
| `east` (拡張子なし) | `east.trace.jsonc` |

### トレース設定ファイルの形式

トレース設定ファイルは JSONC 形式で、コメントを書けます。ルート オブジェクトのキーにサービス ID の十進文字列を指定します。  
サービス設定の `services` オブジェクトと異なり、ルート直下がサービス ID です。サービス ID として解釈できないキーと、重複したキーは誤りです。

```jsonc
{
  // サービス 1001 のトレース設定
  "1001": {
    "verbosity": "head_n",
    "head_bytes": 64,
    "output_dir": "/var/log/porter/trace"
  },
  // サービス 1002 のトレース設定 (記録を止めている)
  "1002": {
    "enabled": false,
    "verbosity": "full",
    "allow_body_types": ["PING", "REPORT"],
    "plaintext": true,
    "output_dir": "/var/log/porter/trace"
  }
}
```

サービスの項目を書くと、`enabled` を省略しても記録が有効になります。記録を止めるには `enabled` に `false` を書きます。

同じサービス設定から同じサービス ID を開く複数のプロセス (送信側と受信側など) は、トレース設定を共有します。  
送信側だけ、または受信側だけを記録する設定はできません。

### トレース設定項目

Table: トレース設定項目一覧

| キー | 型 | 既定値 | 説明 |
|---|---|---|---|
| `enabled` | bool | `true` | 記録の有効・無効。`false` で記録を止めます。 |
| `verbosity` | 文字列 | `metadata` | 詳細度。`metadata` (メタデータのみ)、`head_n` (先頭 N バイト)、`full` (全文)。 |
| `head_bytes` | uint32 | (`verbosity` が `head_n` の場合は必須) | 先頭から保存するバイト数 (1 〜 65411)。 |
| `allow_body_types` | 文字列配列 | `[]` | 本文の保存を許可するパケット種別。`"PING"`、`"REPORT"`、`"FLOW_CONTROL"`、`"HANDSHAKE"` の組み合わせで、大文字と小文字を区別します。`"DATA"`、`"KEY"`、知らない名前、重複は誤りです。DATA とその再送は詳細度に従って常に対象です。 |
| `plaintext` | bool | `false` | 平文で記録する指定。`true` で暗号化した DATA を平文で記録します。`PING`、`REPORT`、`FLOW_CONTROL` にも適用します。`HANDSHAKE` は指定によらず通信時の表現で記録します。 |
| `output_dir` | 文字列 | (`enabled` が `true` の場合は必須) | 保存先ディレクトリの絶対パス。相対パスは誤りです。Linux は `/` で始まるパス、Windows は `C:\` や `C:/` のようにドライブ文字と区切りで始まるパスか、`\\` や `//` で始まる UNC パスです。Windows の `\foo` や `C:foo` は相対パスとして扱います。 |
| `file_size_limit` | uint64 | 67108864 | ファイル 1 個の容量上限 (バイト)。既定は 64 MiB で、1 MiB (1048576) 以上を指定します。 |
| `generations` | uint32 | 10 | 保存世代数。書き込み中のファイルを含めた数で、2 〜 1000 を指定します。 |
| `buffer_limit` | uint64 | 16777216 | 未出力記録のメモリ上限 (バイト)。既定は 16 MiB で、1 MiB (1048576) 以上を指定します。サービスを開く時点で固定し、実行中は変更しません。 |

MiB は 1,048,576 バイトです。知らないキーと型の誤りは誤りです。

### 詳細度の選択基準

Table: 詳細度の選択基準

| 状況 | 詳細度 |
|---|---|
| 経路、再送、破棄の理由だけを調べる | `metadata` |
| 本文の先頭だけを調べる | `head_n` |
| メッセージの内容まで調べる | `full` |
| 記録を必要としない | `enabled` を `false` にする |

暗号化した通信の本文を確認する必要がある場合に限り、`plaintext` を `true` にします。

### 本文の保護

Table: パケット種別ごとの本文の保存

| パケット種別 | 保存の対象 |
|---|---|
| DATA とその再送 | 常に対象 (詳細度に従う) |
| PING、REPORT、FLOW_CONTROL、HANDSHAKE | `allow_body_types` で明示的に許可した場合のみ |
| KEY、種別不明、検証失敗 | 詳細度にかかわらず本文を残しません |

`plaintext` を `true` にすると、暗号化した DATA と、本文の保存を許可した PING、REPORT、FLOW_CONTROL を平文で記録します。  
HANDSHAKE は、`plaintext` の指定によらず通信時の表現で記録します。

### 実行中の設定変更

サービスを開くときにトレース設定ファイルを読みます。  
以後は 1 秒ごとに、トレース設定ファイルの更新時刻、サイズ、ファイルの識別子の組を確かめ、変わったときだけ読み直します。

実行中に変更できるのは、`enabled`、`verbosity`、`head_bytes`、`allow_body_types`、`plaintext`、`output_dir`、`file_size_limit`、`generations` です。  
`buffer_limit` はサービスを開く時点で固定し、実行中は変更しません。

プロセスは、自分が開いたサービス ID の項目だけを検査して使います。ほかのサービスの項目の誤りは無視します。  
自分のサービスの項目に誤りがある場合や、トレース設定ファイルを解析できない場合は、一度読めた後であれば 5 秒まで直前の設定を維持し、直らなければ記録を止めて理由をログに残します。サービスを開く時点では、サービスを開くことは成功させ、記録を始めません。

### トレース設定ファイルの検証

`potr_config_validate_file()` と `porter-config-check` は、サービス設定ファイルと同じディレクトリにトレース設定ファイルがある場合、その内容も検証します。  
トレース設定ファイルがない場合は、正常として扱います。検証は、すべてのサービスの項目の誤りを報告します。

### トレース設定の権限

トレース設定ファイルを変更できる利用者は、サービスの実行ユーザーと管理者に限るよう、配置先の権限を設定してください。  
トレース設定の変更は、記録ファイルの出力先と本文の保存範囲を変えるためです。

### 記録ファイルの形式

記録ファイルは pcapng 形式です。記録 1 件を 1 個の Enhanced Packet Block とし、リンク種別は `LINKTYPE_USER0` です。  
ブロックのパケット データは、記録ヘッダーと観測データ (保存した本文) で構成します。多バイトの項目は、相手の IPv4 アドレスを除き、リトル エンディアンです。

Table: パケットの記録の記録ヘッダー (版 1、112 バイト)

| オフセット | バイト数 | 項目 |
|---|---|---|
| 0 | 1 | 記録ヘッダーの版 |
| 1 | 1 | 記録の種類 |
| 2 | 2 | 記録ヘッダーの長さ。観測データは、この長さの直後から始まる |
| 4 | 1 | 送受信の方向 |
| 5 | 1 | 通信種別 |
| 6 | 1 | 経路の番号 |
| 7 | 1 | 結果 |
| 8 | 2 | 記録の印 |
| 10 | 2 | 有効な項目 |
| 12 | 2 | パケット ヘッダーのフラグ (パケット種別) |
| 14 | 2 | 相手のポート |
| 16 | 4 | 相手の IPv4 アドレス (ネットワーク バイト順) |
| 20 | 4 | データグラムまたはフレームの長さ |
| 24 | 4 | 元の本文の長さ |
| 28 | 4 | 保存した本文の長さ |
| 32 | 8 | サービス ID |
| 40 | 16 | 観測時刻 (UTC) の秒部とナノ秒部 (各 8 バイト) |
| 56 | 16 | 観測時刻 (単調時計) の秒部とナノ秒部 (各 8 バイト) |
| 72 | 16 | セッション開始時刻の秒部とナノ秒部 (各 8 バイト) |
| 88 | 4 | セッション識別子 |
| 92 | 4 | パケット通番 |
| 96 | 8 | 送出番号の下位 64 ビット |
| 104 | 4 | 送信者のメンバー ID |
| 108 | 4 | 送出番号の上位 32 ビット |

記録ヘッダーは自身の長さを持ちます。項目を追加する場合は、版を変えずに末尾へ追加し、長さを増やします。  
読み取り側は長さを確かめ、長さに含まれない項目を「値がない」として扱います。これにより、メンバー ID と送出番号の上位 32 ビットを持たない 104 バイトの記録も、同じ版として読めます。  
メンバー ID を持たない通信種別では、「有効な項目」のメンバー ID のビット (`0x0020`) を立てません。

Table: 記録の結果の値

| 値 | 内容 |
|---|---|
| 0 | 送信に成功した、または受信した入力を受け入れた |
| 1 | 送信に失敗した |
| 16 | ヘッダーを解析できない |
| 17 | サービス ID が異なる |
| 18 | 送信元のアドレスまたはポートが、受け入れる条件に合わない |
| 19 | 認証または開封に失敗した |
| 20 | 再送攻撃の検出で破棄した |
| 21 | 採用していないセッションからの入力である |
| 22 | 受け入れを拒否している相手からの入力である |
| 23 | 相手の数の上限を超える (`PEER_LIMIT`)。新しい端局を受け入れると `max_peers` を超える |
| 24 | 資源が不足している (`RESOURCE`)。受信の状態などを確保できない |
| 25 | 受け取れる大きさを超える (`TOO_LARGE`)。ペイロード長が、受信側の `max_payload` と 1,376 バイトの大きいほうを超える |

16 以上は、受信した入力を破棄した理由です。受信検証を通過した後の破棄 (受信ウィンドウでの重複の除去など) は、破棄として記録しません。

### 記録ファイルの削除

過去の起動の記録ファイルは、自動で削除しません。  
既定値では、再起動のたびに最大 640 MiB (64 MiB × 10 世代) が累積するため、利用側が削除の手順を運用で定めてください。

### トレース設定を変更する CLI

`porter-trace-config` は、トレース設定ファイルのうち、指定したサービスの項目だけを変更する CLI です。  
値の部分だけをテキストとして置き換え、ほかのサービスの設定とコメントを残します。空白や改行は、追加した部分だけ変わります。

```sh
porter-trace-config set     (--config <サービス設定のパス> | --trace-file <トレース設定ファイルのパス>) --service <ID> <キー>=<値> [<キー>=<値> ...]
porter-trace-config clear   (--config <サービス設定のパス> | --trace-file <トレース設定ファイルのパス>) (--service <ID> | --all)
porter-trace-config disable (--config <サービス設定のパス> | --trace-file <トレース設定ファイルのパス>) (--service <ID> | --all)
```

Table: porter-trace-config の操作

| 操作 | 動作 |
| --- | --- |
| `set` | 指定したキーの値を置き換えます。キー、サービスの項目、トレース設定ファイルがなければ追加します。1 回で複数のキーを変更できます。`--all` は指定できません。 |
| `clear` | 対象のサービスの項目を取り除きます。項目がないサービスは記録しません。 |
| `disable` | 対象のサービスの項目を残し、`enabled` を `false` にします。再び有効にするには、`set` で `enabled=true` を指定します。残した設定のまま記録を再開します。 |

- `--config` と `--trace-file` は、どちらか一方を指定します。`--config` を指定した場合は、サービスを開く場合と同じ規則でトレース設定ファイル名を導きます。
- `clear` と `disable` では、`--service` と `--all` のどちらか一方を指定します。対象の項目やトレース設定ファイルがない場合は、何もせずに成功します。再起動時などに、過去に指定した記録を取り消す用途を想定しています。
- サービス ID は、正規の 10 進表記 (先頭の `0` や `+` なし) で指定します。

値は、項目の型に従って引用符なしで書きます。CLI が JSON の字句 (文字列のエスケープを含む) に変換して書き込みます。知らないキーは誤りです。

Table: porter-trace-config の値の書き方

| 型 | 書き方 | 例 |
| --- | --- | --- |
| 真偽値 (`enabled`、`plaintext`) | `true` か `false` | `enabled=false` |
| 整数 (`head_bytes`、`file_size_limit`、`generations`、`buffer_limit`) | 10 進 | `head_bytes=64` |
| 文字列 (`verbosity`、`output_dir`) | 引用符なし | `verbosity=head_n`、`output_dir=/var/log/porter/trace` |
| 文字列の配列 (`allow_body_types`) | コンマ区切り。空にすると空の配列 | `allow_body_types=PING,REPORT`、`allow_body_types=` |

`set` は、置き換える前に、変更したサービスの項目を [トレース設定ファイルの検証](#トレース設定ファイルの検証) と同じ規則で検査します。誤りがあれば置き換えずに終了します。ほかのサービスの項目の誤りは警告として標準エラーに出し、置き換えは行います。`clear` と `disable` は、取り消しの用途のため検査しません。

CLI は、同じディレクトリの一時ファイルに書いてから置き換えます。サービスが書きかけの内容を読むことはありません。

- 一時ファイルには、置き換える前に、元のファイルの所有者、グループ、権限 (Windows では所有者とアクセス許可) を引き継ぎます。トレース設定ファイルを新しく作る場合は、サービス設定のファイルから引き継ぎます。引き継げない場合は、一時ファイルを削除し、元のファイルを残して終了します。
- `--trace-file` で指定したトレース設定ファイルがない場合は、引き継ぎ元がないため作成せずに終了します。
- 置き換えに失敗した場合は、初回の試行の後、3 秒の間隔で 2 回再試行します。Windows では、ほかのプログラムがファイルを開いている間、置き換えが失敗することがあるためです。それでも失敗した場合は、一時ファイルを削除し、元のファイルを残して終了します。

Table: porter-trace-config の終了コード

| 終了コード | 意味 |
| --- | --- |
| 0 | 成功 (変更がない場合を含みます) |
| 1 | 実行の失敗 (引数の誤り、知らないキー、値の書き方の誤り、読み書きの失敗、権限の引き継ぎの失敗、置き換えの失敗) |
| 2 | 設定の誤り (トレース設定ファイルを JSONC として解析できない、対象のサービスの項目が重複している、`set` の検査で誤りがある) |

例:

```sh
# サービス 1001 の記録を、先頭 64 バイトで有効にする
porter-trace-config set --config /etc/porter/east.jsonc --service 1001 verbosity=head_n head_bytes=64 output_dir=/var/log/porter/trace

# すべてのサービスの記録を、設定を残して無効にする
porter-trace-config disable --config /etc/porter/east.jsonc --all
```
