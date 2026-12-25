# 公開 API 仕様

詳細な API 仕様は Doxygen 生成ドキュメントを参照してください。

## 現行実装で押さえるべき要点

- `potr_recv_fn` は全通信種別共通で `peer_id` 引数を持ちます
- `potr_recv_fn` には `POTR_EVENT_PATH_CONNECTED` / `POTR_EVENT_PATH_DISCONNECTED` が追加されています
- `potr_service_send()` は `potr_service_send(handle, peer_id, data, size, flags, results)` の形です。`results` は相手ごとの結果を受け取る構造体で、不要な場合は `NULL` です
- 1:1 モードおよび `unicast` / `multicast` / `broadcast` では `peer_id` に `POTR_PEER_NA` を使用します。片方向の 7 種は `POTR_PEER_NA` と `POTR_PEER_ALL` だけを受け付け、それ以外は `POTR_ERR_INVALID_ARGUMENT` です
- `unicast_bidir` の N:1 モードでは、受信コールバックで渡された `peer_id` を `potr_service_send()` に指定して返信できます。`POTR_PEER_NA` は `POTR_ERR_INVALID_ARGUMENT` です
- `POTR_PEER_ALL` を指定すると、N:1 モードでは全接続ピア宛の一斉送信になります。GROUP (`unicast_raw_group`) では、固定の相手の全員 (起動、受信、接続の有無によらない) と、認識済みの範囲の端局への送信になります
- `potr_peer_disconnect()` は、`unicast_bidir` の N:1 モードだけで使えます。相手との接続をいったん切る操作で、特定の相手からの接続を拒み続ける API はありません。`unicast_raw_group` は相手を待たずに送り続ける種別で接続の概念がないため、`POTR_ERR_UNSUPPORTED` を返し、相手の状態は変わりません
- `unicast_raw_group` の `POTR_EVENT_CONNECTED` / `POTR_EVENT_DISCONNECTED` は、その相手からの受信の状態だけを表し、送信の可否を表しません。切断の通知の後も、固定の相手への送信は続けられます。証明書方式で相手から FIN を受けた後だけは、鍵を確立し直すまで `POTR_ERR_DISCONNECTED` です
- 役割は `POTR_ROLE_SENDER` (1)、`POTR_ROLE_RECEIVER` (2)、`POTR_ROLE_MEMBER` (3、参加者) です。GROUP (`unicast_raw_group`) では `POTR_ROLE_MEMBER` を指定します。GROUP 以外の種別で `POTR_ROLE_MEMBER`、または 0 以外の `member_id` を指定すると、`POTR_ERR_INVALID_ARGUMENT` になります
- `potr_service_open()` と `potr_service_open_from_config()` は、`role` の直後に自局の `member_id`、経路ごとの `bind_addrs`、`bind_addr_count` を取ります
- `potr_peer_find_by_member()`、`potr_peer_find_by_address()`、`potr_peer_get_info()` は、引数とハンドルの検証の後、GROUP 以外の種別では `POTR_ERR_UNSUPPORTED` を返します。公開している通信種別のうち、GROUP は `unicast_raw_group` (11) です
- ワイヤー プロトコル版は 6、共通ヘッダー長は 96 バイト (`member_id` はオフセット 40、`tx_counter_high` は 44、`tx_counter` は 48、`session_tv_nsec` は 88)、`POTR_MAX_PAYLOAD` は 65,411 バイトです
- 同じセッションの中で 2^23 パケットごとに鍵の世代を更新し、送出番号が 2^96 を超えても切断しません。128 ビットの上限に達した場合だけ送信を止めて切断します
- 認証タグの照合失敗が基準 (2^52 ÷ 局数、2 のべきに切り上げ) に達すると、その秘密での受信 (事前共有鍵とグループ鍵では送信も) を止め、その秘密を使う相手を `POTR_EVENT_DISCONNECTED` で切断通知します。以後の送信は `POTR_ERR_DISCONNECTED` を返します

### potr_recv_fn の PATH イベント

`POTR_EVENT_PATH_CONNECTED` / `POTR_EVENT_PATH_DISCONNECTED` のときは、引数の意味が次のように変わります。

Table: PATH イベント時のコールバック引数の意味

| 引数 | 意味 |
|---|---|
| `peer_id` | N:1 モードと GROUP (`unicast_raw_group`) では対象 peer の ID。そのほかの通信種別では `POTR_PEER_NA` |
| `data` | `const int[POTR_MAX_PATH]` の path 論理接続状態スナップショット |
| `size` | 状態が変化した path index |

`path_states` は常にイベント発火後の状態です。`PATH_DISCONNECTED` のときも対象 path は 0 です。  
`CONNECTED` / `DISCONNECTED` は path 論理接続状態の OR が 0->1 / 1->0 に変化したときのみ発火します。  
`unicast_bidir` の N:1 モードのサーバーでは、ヘルス チェックのタイムアウトや `potr_peer_disconnect()` による切断に加えて、フロー制御でほかのピアへの送信を妨げ続けている遅いピアをサーバーが自動的に切断する場合があります。このときも、ヘルス チェックのタイムアウトによる切断と同じく、`POTR_EVENT_PATH_DISCONNECTED` と `POTR_EVENT_DISCONNECTED` を通知します。切断したピアのセッションからのパケットは、切断から猶予時間の 10 倍 (`flow_control_grace × 10`) の間受け入れず、その後に通常どおり受け入れます。クライアントの性能が回復すれば、利用側の操作なしで接続が回復します (切断されていた間のメッセージは再送しません)。

### potr_tracer_get() の戻り値

Table: potr_tracer_get の戻り値一覧

| 戻り値 | 意味 |
|---|---|
| `cplat_tracer *` | 取得した共有トレーサー。利用側は破棄しません |
| `NULL` | トレーサーを生成できませんでした。設定や開始を行わず、必要なら後の呼び出しで再取得します |
| `NULL` (終了処理の開始後) | cplat の終了処理 (`cplat_exit()` や通常の終了) が始まっています。トレーサーは再生成しません |

### potr_service_send() の戻り値

Table: potr_service_send の戻り値一覧

| 戻り値 | 意味 |
|---|---|
| `POTR_OK` | 送信キューへの追加成功 |
| `POTR_ERR_INVALID_ARGUMENT` | ハンドル、データ、サイズ、`peer_id`、または `results` が不正。N:1 モードと GROUP の `POTR_PEER_NA`、片方向で `POTR_PEER_NA` と `POTR_PEER_ALL` 以外の `peer_id`、`capacity` が 1 以上で `items` が `NULL` の `results` が該当 |
| `POTR_ERR_DISCONNECTED` | 論理 CONNECTED 前または切断中。`unicast_bidir`、`unicast_bidir_n1` の未接続 peer、N:1 モードの `POTR_PEER_ALL` で接続済み peer 0 件、GROUP の `POTR_PEER_ALL` で対象の相手 0 件、証明書方式の GROUP で鍵が未確立の相手、`tcp` / `tcp_bidir` の CONNECTED 前または全 path 切断中が該当。ブロッキング送信では、登録の後に、`tcp` / `tcp_bidir` のどの path にも書き込めなかった場合、`unicast_bidir`、`unicast_bidir_n1`、`unicast_raw_group` で宛先へ送れる経路がない場合、送出の前に宛先の peer を切断した場合も該当。認証の失敗の数が基準に達して受信を止めたサービスも、以後の呼び出しでこの値を返す |
| `POTR_ERR_NOT_FOUND` | N:1 モードまたは GROUP で指定した peer が存在しない。GROUP では、割り当てていない `peer_id` と、解放した範囲の端局の `peer_id` が該当 |
| `POTR_ERR_FULL` | `POTR_SEND_BLOCKING` を指定しない送信で、送信キューにメッセージの全断片を登録できる空きがない。N:1 モードでは、宛先の peer がフロー制御で抑制中 (抑制の要求を受けている、または受けた送出上限に達している) の場合も該当。通信記録を使うサービスでは、自局の未出力の記録の量に基づく抑制中の場合も該当 |
| `POTR_ERR_OUT_OF_MEMORY` | `POTR_PEER_ALL` の送信先一覧・圧縮・抑制中の peer 宛ての保留に使う一時領域の確保失敗、または通知領域の確保失敗によるサービスの継続不能 |
| `POTR_ERR_INVALID_HANDLE` | ハンドルが未登録または終了済み |
| `POTR_ERR_UNSUPPORTED` | 片方向の受信専用サービスに送信を要求した |
| `POTR_ERR_CANCELED` | サービスの終了処理による送信中止 |
| `POTR_ERR_PARTIAL` | N:1 モードの待ち合わせを指定した全員送信、または GROUP の全員送信で、一部の相手への送信に成功し、一部の相手への送信に失敗した |
| `POTR_ERR_IO` | 時刻の取得の失敗などにより、サービスを継続できない |
| `POTR_ERR_UNKNOWN` | 圧縮など分類不能な内部処理の失敗、または分類不能な原因によるサービスの継続不能 |

サービスを継続できなくなった後の呼び出しは、継続できなくなった原因のコードを返し続けます。`potr_service_close()` で閉じて、開き直してください。

`POTR_ERR_FULL` を返した場合、そのメッセージは 1 つも登録されていません。  
1 件のメッセージが複数の断片になる場合も、一部の断片だけが登録されることはありません。`POTR_PEER_ALL` の待ち合わせなしの送信は、全 peer の分を登録できなければ、どの peer 宛も登録しません。記録する相手ごとの結果は、全体の結果と同じコードです。  
待ち合わせを指定した N:1 の `POTR_PEER_ALL` と、GROUP の `POTR_PEER_ALL` は、1 人の失敗の後も残りの相手へ送信を続けます。全員が成功した場合は `POTR_OK`、一部だけ成功した場合は `POTR_ERR_PARTIAL`、全員が失敗した場合は最初の失敗コードを返します。対象の相手が 0 人の場合は `POTR_ERR_DISCONNECTED` です。RAW 系は、`flags` の指定によらず常に待ち合わせ送信です。

`results` が `NULL` の場合、相手ごとの結果は格納しません。`NULL` でない場合、呼び出しの入口で `total` を 0 にします。片方向と、宛先が 1 つに定まる送信 (1:1) では `total` は 0 のままです。N:1 と GROUP の個別送信では `total` は 1 です。`POTR_PEER_ALL` の `total` は、N:1 では接続中の相手の数、GROUP では固定の相手の数 (接続の有無によらず、自局を含まない) と認識済みの範囲の端局の数の合計です。証明書方式の GROUP では、接続を通知する前の範囲の端局を数えません。`items` へ書く件数は `capacity` と `total` の小さい方で、試した順に先頭から格納します。`capacity` が 0 のときは `items` を `NULL` にできます。  
利用側は、間隔をおいて再試行するか、メッセージを破棄するかを決めます。断片の数が `send_queue_depth` を超えるメッセージは、`POTR_SEND_BLOCKING` を指定しない送信では常に `POTR_ERR_FULL` になります。  
`POTR_SEND_BLOCKING` を指定した送信は、空きができるまで待って登録し、送出の完了まで待ちます。N:1 モードで宛先の peer がフロー制御で抑制中の場合は、抑制の解除 (送出上限の更新または破棄を含む) またはピアの切断まで待ちます。  
通信記録を使うサービスは、未出力の記録の量が抑制を始める使用率に達すると、解除する使用率に下がるまで送信を抑制します。抑制中は、送信キューの空きの有無にかかわらず、`POTR_SEND_BLOCKING` を指定しない送信は `POTR_ERR_FULL` を返し、指定した送信は解除まで待ちます。記録の書き出しが 1 秒間進まない場合は、記録を止めて抑制を解除するため、書き出し先の障害で送信が止まり続けることはありません。RAW モードは、この抑制の対象外です。使用率の値は [設定ファイル仕様](config.md#未出力の記録の量による抑制) を参照してください。  
OS の受信バッファーに基づく送出上限は、容量 (`flow_control_capacity`) を設定していない構成でも既定で働きます。このため、N:1 モードのサーバーが 1 つの peer へ連続して送信すると、容量を設定していない構成でも、その peer から受けた送出上限に達して、`POTR_SEND_BLOCKING` を指定しない送信が `POTR_ERR_FULL` を返すことがあります。

`POTR_ERR_DISCONNECTED` は「送信先が論理的に CONNECTED していない」ことを示します。GROUP の固定の相手には未接続でも送信するため、未接続だけを理由に返しません。  
双方向通信 (`unicast_bidir`、`unicast_bidir_n1`) と TCP (`tcp`、`tcp_bidir`) では、全グループ不達は全経路の切断と同じ論理切断として扱い、`potr_service_send()` は `POTR_ERR_DISCONNECTED` を返します。  
片方向 (`unicast`、RAW モード) と一対多 (`multicast`、`broadcast`) では、全グループ不達の場合でも `potr_service_send()` は `POTR_ERR_DISCONNECTED` を返さず成功し、全グループの全経路へ送信します。一部の受信者の停止が他の受信者への送信を止めないようにするためです。

ヘッダー定義と引数条件の正本は `app/porter/prod/include/porter.h` および Doxygen 出力を参照してください。

### 設定検証・サービス開始・種別取得 API の戻り値

`potr_service_open()`、`potr_service_open_from_config()`、`potr_service_get_type()`、`potr_config_validate_file()`、`potr_config_list_service_ids()`、`potr_trace_config_path_derive()`、`potr_trace_config_validate_file()` では、API の呼び出し方の誤りと設定内容の誤りを結果コードで区別します。

Table: 設定検証・開始系 API の主な戻り値一覧

| 結果コード | 意味 | 返す主な API |
|---|---|---|
| `POTR_OK` | 成功 | 全 API |
| `POTR_ERR_INVALID_ARGUMENT` | NULL ポインター、未定義の役割、役割とコールバックの組み合わせ、未定義のフラグや予約値の誤り、`member_id` と `bind_addrs` の組み合わせ、`potr_service_open()` の最後の引数 (通信記録の専用ファイルのパス) の誤り | 7 関数すべて |
| `POTR_ERR_INVALID_CONFIG` | 設定ファイルの内容、設定構造体の値、または証明書と鍵の形式・組み合わせの誤り | `potr_trace_config_path_derive()` 以外の 6 関数 (`potr_config_list_service_ids()` は構文とルート構造のみ) |
| `POTR_ERR_UNSUPPORTED` | 未対応の通信種別 | `potr_service_open()`、`potr_service_open_from_config()` |
| `POTR_ERR_NOT_FOUND` | 指定したサービス ID が設定ファイルに存在しない | `potr_service_open_from_config()`、`potr_service_get_type()` |
| `POTR_ERR_IO` | 設定ファイルや認証ファイルを開けない、読み取れない、またはアドレス解決・ソケット操作の失敗 | `potr_trace_config_path_derive()` 以外の 6 関数 |
| `POTR_ERR_OUT_OF_MEMORY` | メモリまたは内部バッファーの確保失敗 | 7 関数すべて |
| `POTR_ERR_UNKNOWN` | スレッド生成など分類不能な内部処理の失敗 | `potr_service_open()`、`potr_service_open_from_config()`、`potr_config_validate_file()` |

`potr_config_validate_file()` と `potr_trace_config_validate_file()` は、トレースへ出力せず `potr_config_validate_options::on_issue` コールバックへ誤りを渡します。`potr_config_validate_file()` は、サービス設定ファイルと、同じディレクトリにある通信記録の専用ファイルの両方を検証します。どちらの誤りかは、`potr_config_issue::file_path` で分かります。`potr_config_validate_file()` は、`on_service` コールバックへ、サービスごとの内容 (`potr_config_service_info`) を渡します。内容は、サービス ID と、送信の速さの制限で使われる値です。`potr_config_service_ids_free()` は `potr_config_list_service_ids()` が返した配列を解放します (`libporter` 内で確保するため、必ず専用関数で解放してください)。`potr_trace_config_path_free()` は `potr_trace_config_path_derive()` が返したパスを解放します。

## スレッド セーフ

各 API のスレッド セーフ性を以下に示します。

Table: porter API のスレッド セーフ性一覧

| API | スレッド セーフ | 備考 |
|---|---|---|
| `potr_service_open()` | はい | 複数スレッドから並行してハンドルを取得可 (低レベル API)。最後の引数のパス、名簿、`bind_addrs` の文字列は呼び出し中だけ参照する |
| `potr_service_open_from_config()` | はい (条件付き) | JSONC 解析はスレッドごとに独立した状態を使い、ほかの解析 (cJSON の直接解析を含む) と並行実行可。ロード後に `cJSON_InitHooks()` を呼ばないこと |
| `potr_service_send()` | はい (条件付き) | 同一ハンドルへの並行送信、close との並行呼び出し可 |
| `potr_service_close()` | はい (条件付き) | 受付済み操作と通知の完了を待つ。同一コールバック内からは拒否。通信記録を利用するサービスでは、記録の書き出しを最長 2 秒待つ |
| `potr_peer_disconnect()` | はい (条件付き) | close との並行呼び出しと、コールバック内からの呼び出し可 |
| `potr_tracer_get()` | はい | 生成失敗後は次の呼び出しで再試行し、成功後は同じ共有ハンドルを返す。NULL の場合は設定と開始を行わず、後で再取得する。cplat の終了処理と並行して porter を使うスレッドを残さないこと。終了処理の前に取得したハンドルを終了処理の開始後に使わないこと |
| `potr_service_get_type()` | はい (条件付き) | JSONC 解析はスレッドごとに独立した状態を使い、ほかの解析 (cJSON の直接解析を含む) と並行実行可。ロード後に `cJSON_InitHooks()` を呼ばないこと |
| `potr_config_validate_file()` | はい (条件付き) | JSONC 解析はスレッドごとに独立した状態を使い、ほかの解析 (cJSON の直接解析を含む) と並行実行可。各呼び出し内でコールバックを直列実行し、トレースへ出力しない。ロード後に `cJSON_InitHooks()` を呼ばないこと |
| `potr_config_list_service_ids()` | はい (条件付き) | JSONC 解析はスレッドごとに独立した状態を使い、ほかの解析 (cJSON の直接解析を含む) と並行実行可。ロード後に `cJSON_InitHooks()` を呼ばないこと |
| `potr_config_service_ids_free()` | はい | 同じ配列を同時に解放しない場合。`potr_config_list_service_ids()` で確保した配列を解放する |
| `potr_trace_config_path_derive()` | はい | 文字列の操作だけで、共有の状態を持たない |
| `potr_trace_config_path_free()` | はい | 同じポインターを同時に解放しない場合。`potr_trace_config_path_derive()` で確保したパスを解放する |
| `potr_trace_config_validate_file()` | はい (条件付き) | JSONC 解析はスレッドごとに独立した状態を使い、ほかの解析 (cJSON の直接解析を含む) と並行実行可。各呼び出し内でコールバックを直列実行し、トレースへ出力しない。ロード後に `cJSON_InitHooks()` を呼ばないこと |
| `potr_member_id_resolve()` | はい | 名簿のポインターは呼び出し中だけ参照する。共有の状態を持たない |
| `potr_member_id_resolve_from_config()` | はい (条件付き) | JSONC 解析はスレッドごとに独立した状態を使い、ほかの解析 (cJSON の直接解析を含む) と並行実行可。ロード後に `cJSON_InitHooks()` を呼ばないこと |
| `potr_peer_find_by_member()` | はい | 同一ハンドルへの並行呼び出し可 |
| `potr_peer_find_by_address()` | はい | 同一ハンドルへの並行呼び出し可 |
| `potr_peer_get_info()` | はい | 同一ハンドルへの並行呼び出し可 |

> [!IMPORTANT]
> JSONC 解析をほかの解析と並行に実行できるのは、`app/cjson` の libcjson_app が、同梱の cJSON 本体へ独自のパッチ (`patches/0003-thread-local-global-error.patch`) を当て、解析の誤りの位置 (`global_error`) をスレッド ローカルにしているためです。  
> ビルド時に `cJSON_PatchCheck.h` でパッチ `0003` の適用を検査し、パッチのない `cJSON.h` の取り込みをコンパイル エラーとして検出します。  
> パッチを当てていない cJSON (上流の配布物やシステムの cJSON) とリンクした場合は、この並行実行は成り立ちません。

通知はハンドルごとの専用スレッドで、登録順に直列実行します。  
I/O を保護するロックを保持して利用者のコールバックを呼び出しません。

Table: 受信コールバック内から呼び出した場合の動作

| API | 同一ハンドルのコールバック内から呼び出した場合 |
| --- | --- |
| `potr_service_send()` | N:1 を含め、通常の送信動作に対応。ブロッキング指定も可 |
| `potr_service_close()` | `POTR_ERR_UNSUPPORTED`。終了要求を設定しない |
| `potr_peer_disconnect()` | N:1 で切断可能。切断通知は現在のコールバックの後に実行 |

### サービスを開く API の使い分け

Table: サービス開始 API の入力と用途の使い分け

| API | 入力 | 用途 |
|---|---|---|
| `potr_service_open()` | `potr_global_config` + `potr_service_def` + `member_id` + `bind_addrs` + 通信記録の専用ファイルのパス | テストやプログラム的な設定構築。構成ファイル不要 |
| `potr_service_open_from_config()` | 構成ファイル パス + service_id + `member_id` + `bind_addrs` | 構成ファイルからサービスを開く |

`potr_service_open_from_config()` の実装は構成ファイルを解析して構造体を構築し、`potr_service_open()` と同じ処理でサービスを開きます。

#### potr_service_open() の引数

`potr_service_open()` は 9 引数です。`role` の直後が自局の `member_id`、経路ごとの `bind_addrs`、`bind_addr_count` で、最後の引数が通信記録の専用ファイルのパスです。

```c
int potr_service_open(const potr_global_config *global, const potr_service_def *service, potr_role role,
                      uint32_t member_id, const char *const *bind_addrs, size_t bind_addr_count,
                      potr_recv_fn callback, potr_context **handle, const char *trace_config_path);
```

`potr_service_open_from_config()` は 8 引数で、通信記録のパスは取りません。

```c
int potr_service_open_from_config(const char *config_path, int64_t service_id, potr_role role,
                                  uint32_t member_id, const char *const *bind_addrs, size_t bind_addr_count,
                                  potr_recv_fn callback, potr_context **handle);
```

片方向の 7 種 (RAW 3 種、`unicast`、`multicast`、`broadcast`、`tcp`) と、移行の間の旧種別 (`unicast_bidir`、`unicast_bidir_n1`、`tcp_bidir`) では、`member_id` に 0 を渡し、`bind_addrs` は `NULL`、`bind_addr_count` は 0 にします。`POTR_ROLE_MEMBER`、0 以外の `member_id`、`NULL` でない `bind_addrs` は `POTR_ERR_INVALID_ARGUMENT` です。`bind_addrs` が `NULL` で `bind_addr_count` が 0 でない場合も同じです。

GROUP の種別では、`POTR_ROLE_MEMBER`、名簿に含まれる 1 以上 `UINT32_MAX` 以下の `member_id`、通知先のコールバックが必須です。この組み合わせを外れると `POTR_ERR_INVALID_ARGUMENT` です。公開している GROUP の種別は `unicast_raw_group` だけです。未実装の GROUP の種別名を設定に書くと、未知の `type` として設定エラーになります。

GROUP の種別で `bind_addrs` を渡した場合、要素数は `POTR_MAX_PATH` (8) 以下です。配列の先頭が経路 1 (`addr1`) に対応します。各要素は、同じ経路の名簿の固定アドレスまたは CIDR 範囲に含まれる IPv4 アドレスです。範囲外、解釈できないアドレス、名簿にない経路への指定は `POTR_ERR_INVALID_ARGUMENT` です。空文字列の要素は、その経路を指定しないものとして扱います。`bind_addrs` を渡し、名簿に `member_id` がない場合は `POTR_ERR_INVALID_CONFIG` です。`bind_addrs` を渡さない場合に名簿にない `member_id` をどう返すかは、公開ヘッダーが結果コードを個別に定めていません。

最後の引数には、[通信記録](functional-spec/trace.md) の専用ファイルのパスを渡します。

Table: potr_service_open() の最後の引数の値と結果

| 値 | 結果 |
| --- | --- |
| `NULL` | サービスを開き、そのサービスでは通信記録を利用しません。 |
| 空文字列、OS が扱えない長さのパス | 呼び出し方の誤りとして `POTR_ERR_INVALID_ARGUMENT` を返し、サービスを開きません。 |
| 相対パス | プロセスのカレント ディレクトリを基準にします。 |

OS が扱える長さは、終端のヌル文字を含めて cplat の `PLATFORM_LONG_PATH_UTF8_SIZE` に収まる長さです。  
パスの文字列は呼び出し中だけ参照し、porter が複製して保持します。  
指定したパスに専用ファイルがない場合と、専用ファイルを解析できない場合も、サービスを開くことは成功します。

`potr_service_open_from_config()` は、専用ファイルのパスを構成ファイルのパスから導きます (`potr_trace_config_path_derive()` と同じ規則)。  
導いたパスが OS の扱える長さを超える場合は、サービスを開くことを成功させ、通信記録を利用せず、理由を `WARNING` のトレースに 1 回残します。

`role` の直後に 3 引数が増える前の呼び出しとは、ソースとバイナリのどちらにも互換性がありません。次の手順で移行してください。

1. `potr_service_open()` では、`role` の直後に `member_id`、`bind_addrs`、`bind_addr_count` を足し、通信記録のパスを最後の引数のままにします。通信記録を利用しない場合、最後の引数は `NULL` です。片方向と移行の間の旧種別では `0, NULL, 0` を渡します。
2. `potr_service_open_from_config()` でも、`role` の直後に同じ 3 引数を足します。
3. 呼び出し元を、この宣言を持つヘッダーで再コンパイルし、同じ版の `libporter` とともに配布します。

#### 名簿、相手の識別子、送信結果の型

`potr_peer_id` は 64 ビットの符号なし整数です。`POTR_PEER_NA` は 0、`POTR_PEER_ALL` は `UINT64_MAX` です。N:1 の有効な相手の識別子は、この 2 つの予約値以外です。1:1 と、相手を区別しない通信種別では `POTR_PEER_NA` を使います。

Table: 名簿、相手の情報、送信結果の型

| 型 | 内容 |
|---|---|
| `potr_member_def` | 名簿の 1 メンバー。`member_id` (1 以上 `UINT32_MAX` 以下。0 は予約)、`addr[POTR_MAX_PATH]` (経路ごとの固定 IPv4 または CIDR。未使用は `NULL`)、`cert_name` (証明書の SAN の DNS 名または URI。指定すると、CA 検証と `pinned_certs` との一致のどちらを満たした場合も照合し、不一致なら拒否する。省略は `NULL` で、CA 検証では `peer_names` で照合し、`pinned_certs` に一致した場合は受理する。空文字列は設定エラー) |
| `potr_peer_path_addr` | 判明した経路 1 件。`path_index` (0 から `POTR_MAX_PATH - 1`) と、終端 NUL を含む `address` |
| `potr_peer_info` | `potr_peer_get_info()` の結果。`member_id`、有効な経路数 `path_count`、`paths[POTR_MAX_PATH]` |
| `potr_send_result` | 相手 1 人の送信結果。`peer_id` と `result` (`POTR_OK` または `POTR_ERR_*`) |
| `potr_send_results` | `items`、`capacity`、呼び出し完了時の全対象件数 `total`。`items` には `capacity` と `total` の小さい方の件数を格納する |

`potr_service_def` の GROUP 用フィールドは、共通ポート `port` (1 から 65535)、名簿の配列 `members`、件数 `member_count` です。名簿と `bind_addrs` のポインターは、`potr_service_open()` と `potr_member_id_resolve()` の呼び出し中だけ参照し、porter は保持しません。

設定の検証で使う役割のビットは、`POTR_CONFIG_ROLE_SENDER` (0x1)、`POTR_CONFIG_ROLE_RECEIVER` (0x2)、`POTR_CONFIG_ROLE_MEMBER` (0x4) です。`POTR_CONFIG_ROLE_ALL` はこの 3 つの論理和です。

#### 自局のメンバー ID の判定

`potr_member_id_resolve()` はサービス定義の名簿と、自局インターフェイスの IPv4 アドレスから、自局のメンバー ID を 1 つ決めます。同じメンバーに複数の経路で一致しても 1 件です。

Table: potr_member_id_resolve の戻り値一覧

| 戻り値 | 意味 |
|---|---|
| `POTR_OK` | 一致が 1 件で、`member_id_out` にその ID を格納した |
| `POTR_ERR_INVALID_ARGUMENT` | `service` または `member_id_out` が `NULL` |
| `POTR_ERR_INVALID_CONFIG` | 名簿が不正、または一致が 2 件以上 |
| `POTR_ERR_NOT_FOUND` | 一致するメンバーがない |
| `POTR_ERR_IO` | 自局アドレスの列挙に失敗した |

名簿が空、`member_id` が 0、ID の重複、経路のアドレスが 1 つもない、空文字列または解釈できないアドレス、空の `cert_name` は名簿が不正です。GROUP 以外の 10 種のサービス定義は名簿を持たないため、そのまま渡すと `POTR_ERR_INVALID_CONFIG` になります。

`potr_member_id_resolve_from_config()` は、設定ファイルの指定サービスを参加者の役割で読み、同じ判定をします。

Table: potr_member_id_resolve_from_config の戻り値一覧

| 戻り値 | 意味 |
|---|---|
| `POTR_OK` | 一致が 1 件で、`member_id_out` にその ID を格納した |
| `POTR_ERR_INVALID_ARGUMENT` | `config_path` または `member_id_out` が `NULL` |
| `POTR_ERR_INVALID_CONFIG` | 設定または名簿が不正、または一致が 2 件以上 |
| `POTR_ERR_NOT_FOUND` | 指定サービスがない、または一致するメンバーがない |
| `POTR_ERR_OUT_OF_MEMORY` | メモリを確保できない |
| `POTR_ERR_IO` | 設定ファイルの読み取り、または自局アドレスの列挙に失敗した |

#### 相手の検索

3 つの検索 API は、引数とハンドルの検証の後、GROUP (`unicast_raw_group`) 以外の種別では `POTR_ERR_UNSUPPORTED` を返します。  
サイジングや資源数の目安は [サイジングと設計パラメーター](sizing.md) を参照してください。

`member_id` が 0、検索アドレスが空または IPv4 として解釈できない、`peer_id` が `POTR_PEER_NA` または `POTR_PEER_ALL`、出力先が `NULL`、ハンドルが `NULL` の場合は、種別の判定より前に `POTR_ERR_INVALID_ARGUMENT` です。未登録または終了済みのハンドルは `POTR_ERR_INVALID_HANDLE` です。サービスを継続できない場合は、`potr_service_send()` と同じく、その原因のコードを返します。

Table: 相手の検索 API の引数と、GROUP での戻り値

| API | 入力 | GROUP での契約 |
|---|---|---|
| `potr_peer_find_by_member()` | 固定メンバーの ID | 成功で `peer_id`。範囲のメンバー ID は `POTR_ERR_INVALID_ARGUMENT`。自局の ID と不在は `POTR_ERR_NOT_FOUND` |
| `potr_peer_find_by_address()` | 端局の IPv4 アドレス | 成功で `peer_id`。複数のピアに一致すると `POTR_ERR_INVALID_ARGUMENT`。認識済みのピア (証明書方式で接続通知前の端局を除く) がないと `POTR_ERR_NOT_FOUND` |
| `potr_peer_get_info()` | `peer_id` | 成功でメンバー ID と判明している経路のアドレス。予約値は `POTR_ERR_INVALID_ARGUMENT`。不在は `POTR_ERR_NOT_FOUND` |

#### potr_service_def の証明書方式設定

`potr_service_def` を 0 初期化した場合、`auth` は `POTR_AUTH_PSK` (事前共有鍵方式) になります。証明書方式 (`POTR_AUTH_CERT`) を使用する場合は、次のメンバーを設定して `potr_service_open()` へ渡します。

Table: 証明書方式の設定を渡す `potr_service_def` のメンバー

| メンバー | 型 | 内容 |
|---|---|---|
| `auth` | `potr_auth` | `POTR_AUTH_PSK` (0: 事前共有鍵方式) または `POTR_AUTH_CERT` (1: 証明書方式) |
| `cert_file` | `const char *` | 自端の証明書ファイル (PEM 形式)。`POTR_AUTH_CERT` で必須 |
| `key_file` | `const char *` | 自端の秘密鍵ファイル (PEM 形式)。`POTR_AUTH_CERT` で必須 |
| `ca_file` | `const char *` | 信頼する CA の証明書ファイル (PEM 形式)。`pinned_certs` との少なくとも一方が必須 |
| `crl_file` | `const char *` | 失効リスト ファイル (PEM 形式)。省略時は `NULL` |
| `pinned_certs` | `const char *const *` | 直接登録する相手の証明書ファイル (PEM 形式) のパス配列 |
| `pinned_cert_count` | `size_t` | `pinned_certs` の要素数 |
| `peer_names` | `const char *const *` | CA 検証で証明書の SAN (DNS 名または URI) と照合する相手名の配列。GROUP で `cert_name` を指定したメンバーには、`cert_name` を使う |
| `peer_name_count` | `size_t` | `peer_names` の要素数。`ca_file` 指定時は 1 以上が必須 |

これらのポインターおよび配列内の文字列は `potr_service_open()` の呼び出し中だけ参照し、porter は保持しません (証明書、秘密鍵、CRL は open 時に 1 回だけ読み込みます)。

### ハンドルとスレッドの対応

- **同一ハンドルの `potr_service_send()` は、複数スレッドから同時に呼び出せます。** 1 メッセージの断片は他のメッセージと交互に並ばずに送られます。各スレッド内の送信順序は保たれ、スレッド間の順序は送信キューへの登録順になります。
- `potr_service_close()` と他 API は同一ハンドルへ並行して呼び出せます。受付停止前に受け付けた操作は完了を待ち、以後の新しい操作は `POTR_ERR_CANCELED` を返します。
- **ハンドルが異なれば、別スレッドから独立して使用できます。** スレッド A でサービス 1001 を、スレッド B でサービス 1002 を同時に運用することは問題ありません。
- `potr_service_open()` / `potr_service_open_from_config()` でのハンドル作成スレッドと、その後 `potr_service_send()` を呼び出すスレッドが異なっていても構いません。

`POTR_SEND_BLOCKING` を指定した送信は、自分が登録した最後の断片の送信が終わるまで待ちます。  
送信スレッドは登録順に送信するため、復帰した時点で、それ以前に登録された送信も送信済みです。  
自分の送信は、直前に登録された他の送信と同じ UDP パケットにまとめられる場合があります。  
登録した後に自分のメッセージを送出できなかった場合は、その理由の結果コードを返します。複数の断片に分かれるメッセージでは、最初に送出できなかった断片の理由です。並行する他の送信の成否は、戻り値に影響しません。

Table: 登録した後に送出できなかった場合の、ブロッキング送信の戻り値

| 状況 | 戻り値 |
|---|---|
| TCP でどの path にも書き込めない (書き込めなかった path は切断して再接続する) | `POTR_ERR_DISCONNECTED` |
| `unicast_bidir` と `unicast_bidir_n1` で、宛先へ送れる経路グループがない (`unicast_bidir` で、相手の再起動を通知してから再び接続するまでの間を含む) | `POTR_ERR_DISCONNECTED` |
| `unicast_raw_group` で、宛先の peer へ送る経路が 1 つも開いていない、または証明書方式の鍵が失われた | `POTR_ERR_DISCONNECTED` |
| 送出の前に、宛先の peer を切断した、または宛先の peer 宛ての未送信のデータを捨てた | `POTR_ERR_DISCONNECTED` |
| パケットを組み立てられない、または暗号化できない | その原因の結果コード |
| フロー制御で抑制中の peer 宛ての断片を、保留する領域を確保できない | `POTR_ERR_OUT_OF_MEMORY` |

UDP の `sendto()` そのものの失敗は、送出した後の欠落と同じく扱い、失敗として返しません。

[送信の速さの制限](config.md#送信の速さの制限) により送出を遅らせた場合も、戻り値と待ち方は変わりません。送信キューが満杯になれば、非ブロッキングの送信は `POTR_ERR_FULL` を返し、ブロッキングの送信は空きを待ちます。

### close と無効ハンドル

正常 close は受付済み操作、送信キュー、登録済み通知の完了を待って資源を回収します。  
[送信の速さの制限](config.md#送信の速さの制限) を設定した UDP のサービスでは、送信キューの残りの送出も上限を守るため、残りの量に応じて close が戻るまでの時間が延びます。UDP の close は、残りを送り終えるまで疎通確認 (PING) を続け、その後に FIN を送ります。上限が制御パケットの量より低いと、残りを送れず、相手がつながっている間は close が戻りません ([send_rate_limit を低くするときの注意](config.md#send_rate_limit-を低くするときの注意))。  
進行中に別スレッドが同じハンドルを close すると `POTR_ERR_CANCELED` を返します。  
回収後の send、disconnect、close は `POTR_ERR_INVALID_HANDLE` を返し、その値を新しい接続へ再利用しません。  
TCP の FIN 待機失敗で資源回収を完了した場合は、ハンドルは終了済みです。  
TCP 通信種別では、close 開始時に `tcp_close_timeout` から 1 つの絶対期限を決定し、受付済み API の通信待機の回収、送信キューの排出、FIN の送信、および FIN_ACK の待機で同じ期限を共有します (段階の移行や再試行で期限を延長しません)。期限を超過した場合は、送信キューの中断と未送信データの破棄、通信待機の解除を行い、参照とスレッドをすべて回収してから `POTR_ERR_TIMEOUT` を返します。`tcp_close_timeout` が 0 の場合も、同じ期限で各待機を打ち切り、使用中の資源を回収前に解放しません。  
TCP 通信種別で close 開始時に相手端の正常な FIN を受理済みの場合は FIN を送らず、相手 FIN 受理後に DATA を送信していなければ `POTR_OK`、送信していれば `POTR_ERR_DISCONNECTED` を返します。FIN_ACK 待機中に全パスが切断された場合もタイムアウトを待たずに復帰し、相手 FIN 受理済みなら受理後の DATA 送信の有無で、未受理なら現セッションの送信済みデータの有無で `POTR_OK` または `POTR_ERR_DISCONNECTED` を返します。  
TCP 通信種別で、送信を続けられない異常が起き、登録済みのデータを送信できなかった場合、close は `POTR_ERR_DISCONNECTED` を返します。期限を超過した場合は `POTR_ERR_TIMEOUT` を優先します。

通信記録を利用するサービスの close は、通信スレッド (送信、受信、ヘルス チェック、接続) の停止後に新しい記録の受付を終え、受付済みの記録の書き出しを待ちます。FIN と FIN_ACK も記録に残ります。

- 書き出しを待つ時間は最大 1 秒です。1 秒たっても書き終わらない記録は捨て、捨てた件数を記録ファイルとトレースに残します。
- 記録を捨てた後、書き出しを担うスレッドの終了をさらに最大 1 秒待ちます。close が通信記録のために待つ時間は、サービス 1 つあたり最長 2 秒です。複数のサービスを順に閉じると、所要時間は足し合わされます (出力先が止まった 10 個のサービスを順に閉じると最長 20 秒)。
- 記録の終了の失敗は close の戻り値に反映しません。戻り値は通信の結果だけで決まります。
- 2 秒たっても書き出しを担うスレッドが終わらない場合 (出力先への書き込みが戻らない場合など) は、close はそのスレッドを切り離して戻ります。切り離したスレッドは、書き込みが戻った後に残りの記録を捨てて終わります。
- 切り離したスレッドは `libporter` への参照を保持するため、利用側が `libporter` をアンロードしても、スレッドが終わるまでライブラリがメモリに残る場合があります。アンロードの前の待ち合わせは不要です。
- 切り離したスレッドが残ったままプロセスが終了する場合、プロセスの終了はスレッドを待ちません。記録ファイルは読み出せる最後の完全な記録までになり、未出力の記録は失われます。

通知領域と通信資源は close で回収します。  
古いハンドルを識別する軽量な制御情報はライブラリの存続中保持するため、その保持量は累計 open 数に比例します。  
x64 の Windows での測定では、1 ハンドルあたり 150〜190 バイト程度でした。open と close を長期間繰り返す用途では、この増加を見込んでください。

### 通知継続不能のエラー イベント

`POTR_EVENT_ERROR` は通知領域を確保できず、通常の通知を継続できなくなったことを表します。  
`peer_id` は `POTR_PEER_NA`、`data` は `const int *` の原因コード、`size` は `sizeof(int)` です。  
現在の原因コードは `POTR_ERR_OUT_OF_MEMORY` です。  
先に登録できた通知の後に 1 回だけ通知し、以後の通常通知は登録しません。  
通知領域の確保失敗後は通常操作と送信待機が `POTR_ERR_OUT_OF_MEMORY` で失敗し、外部スレッドの close で回収できます。

コールバックに時間がかかる間も I/O は進み、未処理通知を保持する領域が動的に増えます。  
コールバックの処理が受信より遅い間は、保持する領域が受信データ量に比例して増え、通知の遅延も伸び続けます。  
未処理通知をすべて消費した後も、プロセスのメモリ使用量がすぐに減るとは限りません。確保済みの領域は close で回収します。  
受信の速さに対してコールバックが遅くなる用途では、コールバックで重い処理を行わず、利用側のキューと別スレッドへ渡してください。  
受信側の構成で `flow_control_capacity` を指定すると、未処理の DATA の量に応じて送信側の送出を止められます (フロー制御)。容量を超えた DATA は破棄され、`POTR_EVENT_DISCONNECTED` が通知されます。容量を指定しない場合も、再送を行う UDP の通信種別の受信側は、OS の受信バッファーの大きさに基づく送出上限で、送信側の送出を抑えます。設定は [設定ファイル仕様](config.md) の「フロー制御の設定」を参照してください。  
コールバックへ渡した領域は復帰まで有効であり、復帰後に参照する内容は利用側で複製します。  
受信パケットの認証タグ不一致または圧縮データの展開失敗を検出した場合は、そのパケットを破棄し、`POTR_EVENT_DATA` は通知しません。  
close の成功復帰後には、当該ハンドルのコールバックは実行されません。
