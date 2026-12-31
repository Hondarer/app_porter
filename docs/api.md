# 公開 API 仕様

詳細な API 仕様は Doxygen 生成ドキュメントを参照してください。

## 現行実装で押さえるべき要点

- `potr_recv_fn` は全通信種別共通で `peer_id` 引数を持ちます
- `potr_recv_fn` には `POTR_EVENT_PATH_CONNECTED` / `POTR_EVENT_PATH_DISCONNECTED` が追加されています
- `potr_service_send()` は `potr_service_send(handle, peer_id, data, size, flags, results)` の形です。`results` は相手ごとの結果を受け取る構造体で、不要な場合は `NULL` です
- 1:1 モードおよび `unicast` / `multicast` / `broadcast` では `peer_id` に `POTR_PEER_NA` を使用します。片方向の 7 種は `POTR_PEER_NA` と `POTR_PEER_ALL` だけを受け付け、それ以外は `POTR_ERR_INVALID_ARGUMENT` です
- `unicast_bidir` の N:1 モードでは、受信コールバックで渡された `peer_id` を `potr_service_send()` に指定して返信できます。`POTR_PEER_NA` は `POTR_ERR_INVALID_ARGUMENT` です
- `POTR_PEER_ALL` を指定すると、N:1 モードでは全接続ピア宛の一斉送信になります。GROUP (`unicast_raw_group`) では、固定の相手の全員 (起動、受信、接続の有無によらない) と、認識済みの範囲の端局への送信になります
- `potr_peer_disconnect()` は、`unicast_bidir` の N:1 モードだけで使えます。相手との接続をいったん切る操作で、切った相手は再び接続できます。`unicast_raw_group` は相手を待たずに送り続ける種別で接続の概念がないため、`POTR_ERR_UNSUPPORTED` を返し、相手の状態は変わりません
- 特定の相手や経路との通信を止め続けるには、`potr_service_block()` で閉塞します。相手の単位の閉塞は GROUP (`unicast_raw_group`) だけで使え、片方向の 7 種ではサービス全体と経路を閉塞できます。詳細は [閉塞と接続を求める API](#閉塞と接続を求める-api) を参照してください
- `unicast_raw_group` の `POTR_EVENT_CONNECTED` / `POTR_EVENT_DISCONNECTED` は、その相手からの受信の状態だけを表し、送信の可否を表しません。切断の通知の後も、固定の相手への送信は続けられます。証明書方式で相手から FIN を受けた後だけは、鍵を確立し直すまで `POTR_ERR_DISCONNECTED` です
- 役割は `POTR_ROLE_SENDER` (1)、`POTR_ROLE_RECEIVER` (2)、`POTR_ROLE_MEMBER` (3、参加者) です。GROUP (`unicast_raw_group`) では `POTR_ROLE_MEMBER` を指定します。GROUP 以外の種別で `POTR_ROLE_MEMBER`、または 0 以外の `member_id` を指定すると、`POTR_ERR_INVALID_ARGUMENT` になります
- `potr_service_open()` と `potr_service_open_from_config()` は、`role` の直後に自局の `member_id`、経路ごとの `bind_addrs`、`bind_addr_count`、閉塞した状態で開くための `blocks`、`block_count` を取ります
- `potr_peer_find_by_member()`、`potr_peer_find_by_address()`、`potr_peer_get_info()` は、引数とハンドルの検証の後、GROUP 以外の種別では `POTR_ERR_UNSUPPORTED` を返します。公開している通信種別のうち、GROUP は `unicast_raw_group` (11) です
- ワイヤー プロトコル版は 7、共通ヘッダー長は 96 バイト (`member_id` はオフセット 40、`tx_counter_high` は 44、`tx_counter` は 48、`session_tv_nsec` は 88)、`POTR_MAX_PAYLOAD` は 65,411 バイトです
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
| `POTR_OK` | 送信キューへの追加成功。ブロッキング送信では、OS への送出まで終えた。相手に届いたことは表さない。再送を行う UDP と TCP では、[サービスを閉じるときの戻り値](#close-と無効ハンドル) で確かめる |
| `POTR_ERR_INVALID_ARGUMENT` | ハンドル、データ、サイズ、`peer_id`、または `results` が不正。N:1 モードと GROUP の `POTR_PEER_NA`、片方向で `POTR_PEER_NA` と `POTR_PEER_ALL` 以外の `peer_id`、`capacity` が 1 以上で `items` が `NULL` の `results` が該当 |
| `POTR_ERR_DISCONNECTED` | 論理 CONNECTED 前または切断中。`unicast_bidir`、`unicast_bidir_n1` の未接続 peer、N:1 モードの `POTR_PEER_ALL` で接続済み peer 0 件、GROUP の `POTR_PEER_ALL` で対象の相手 0 件、証明書方式の GROUP で鍵が未確立の相手、`tcp` / `tcp_bidir` の CONNECTED 前または全 path 切断中が該当。ブロッキング送信では、登録の後に、`tcp` / `tcp_bidir` のどの path にも書き込めなかった場合、`unicast_bidir`、`unicast_bidir_n1`、`unicast_raw_group` で宛先へ送れる経路がない場合、送出の前に宛先の peer を切断した場合も該当。認証の失敗の数が基準に達して受信を止めたサービスも、以後の呼び出しでこの値を返す |
| `POTR_ERR_NOT_FOUND` | N:1 モードまたは GROUP で指定した peer が存在しない。GROUP では、割り当てていない `peer_id` と、解放した範囲の端局の `peer_id` が該当 |
| `POTR_ERR_FULL` | `POTR_SEND_BLOCKING` を指定しない送信で、送信キューにメッセージの全断片を登録できる空きがない。N:1 モードでは、宛先の peer がフロー制御で抑制中 (抑制の要求を受けている、または受けた送出上限に達している) の場合も該当。通信記録を使うサービスでは、自局の未出力の記録の量に基づく抑制中の場合も該当 |
| `POTR_ERR_OUT_OF_MEMORY` | `POTR_PEER_ALL` の送信先一覧・圧縮・抑制中の peer 宛ての保留に使う一時領域の確保失敗、または通知領域の確保失敗によるサービスの継続不能 |
| `POTR_ERR_INVALID_HANDLE` | ハンドルが未登録または終了済み |
| `POTR_ERR_UNSUPPORTED` | 片方向の受信専用サービスに送信を要求した |
| `POTR_ERR_CANCELED` | サービスの終了処理による送信中止。ブロッキング送信では、再送を行う UDP と TCP の close の期限 (`close_timeout`) を過ぎ、待っていたメッセージを捨てた場合も該当 |
| `POTR_ERR_PARTIAL` | N:1 モードの待ち合わせを指定した全員送信、または GROUP の全員送信で、一部の相手への送信に成功し、一部の相手への送信に失敗した |
| `POTR_ERR_BLOCKED` | サービス全体、宛先の相手、または宛先へのすべての経路を閉塞している。GROUP の全員送信で、閉塞している相手を除いた結果、対象の相手が 0 件になった場合も該当。待ち合わせ中に閉塞した場合も、この値を返す |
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
相手が受け取ったと知らせる前に送れる DATA は、peer ごとに最大 255 パケットです。`unicast_bidir_n1` の `POTR_PEER_ALL` では、この範囲を使い切った peer が 1 つでもあると、`POTR_SEND_BLOCKING` を指定しない送信は、どの peer 宛も登録せずに `POTR_ERR_FULL` を返します。連続して送る場合は `POTR_SEND_BLOCKING` を指定してください。

`POTR_ERR_DISCONNECTED` は「送信先が論理的に CONNECTED していない」ことを示します。GROUP の固定の相手には未接続でも送信するため、未接続だけを理由に返しません。  
双方向通信 (`unicast_bidir`、`unicast_bidir_n1`) と TCP (`tcp`、`tcp_bidir`) では、全グループ不達は全経路の切断と同じ論理切断として扱い、`potr_service_send()` は `POTR_ERR_DISCONNECTED` を返します。  
片方向 (`unicast`、RAW モード) と一対多 (`multicast`、`broadcast`) では、全グループ不達の場合でも `potr_service_send()` は `POTR_ERR_DISCONNECTED` を返さず成功し、全グループの全経路へ送信します。一部の受信者の停止が他の受信者への送信を止めないようにするためです。

ヘッダー定義と引数条件の正本は `app/porter/prod/include/porter.h` および Doxygen 出力を参照してください。

### potr_service_renew_group_key() の戻り値

証明書方式の一対多の送信者が、周期を待たずにグループ鍵を替えます。`crl_file` を更新した直後に呼び出すと、失効が早く効きます。処理を始めるとすぐに戻り、切り替えの完了を待ちません。処理の内容は [グループ鍵の番号と切り替え](protocol.md#グループ鍵の番号と切り替え) を参照してください。

Table: potr_service_renew_group_key の戻り値一覧

| 戻り値 | 意味 |
|---|---|
| `POTR_OK` | 処理を始めた。実行中の場合は、切り替えの後にもう 1 回行う |
| `POTR_ERR_INVALID_ARGUMENT` | ハンドルが `NULL` |
| `POTR_ERR_UNSUPPORTED` | 証明書方式の一対多の送信者ではない |
| `POTR_ERR_BLOCKED` | サービス全体、またはすべての経路を閉塞している |
| `POTR_ERR_INVALID_HANDLE` | ハンドルが未登録または終了済み |
| `POTR_ERR_CANCELED` | サービスの終了処理が始まっている |
| 継続できなくなった原因のコード | サービスを継続できない。コードは [potr_service_send()](#potr_service_send-の戻り値) と同じ |

### 閉塞と接続を求める API

閉塞は、サービスを開いたまま、選んだ範囲の通信を止める操作です。閉塞は解除するまで続きます。相手の再起動や `peer_id` の変更では消えず、サービスを閉じると消えます。設定ファイルには書けません。

Table: 閉塞の単位と、接続を求める関数を使える種別

| 種別 | サービス全体 | 経路 | 相手 | 特定の相手の特定の経路 | 接続を求める関数 |
|---|---|---|---|---|---|
| `unicast_raw_group` | ○ | ○ | ○ | ○ | ○ |
| `unicast_raw`、`multicast_raw`、`broadcast_raw` | ○ | ○ | × | × | × |
| `unicast`、`multicast`、`broadcast` | ○ | ○ | × | × | × |
| `tcp` | ○ | ○ | × | × | × |
| `unicast_bidir`、`unicast_bidir_n1`、`tcp_bidir` | × | × | × | × | × |

片方向の種別には、相手を区別する名簿がないため、相手の単位を使えません。閉塞は、送信役と受信役のどちらでも行えます。

単位は、相手 (`peer`) と経路の番号 (`path_index`) の組み合わせで決まります。経路の番号は 0 から始まり、`potr_peer_path_addr.path_index` と同じです。

Table: 引数と閉塞の単位

| 相手 (`peer`) | 経路 (`path_index`) | 単位 |
|---|---|---|
| `POTR_BLOCK_ALL_PEERS` | `POTR_BLOCK_ALL_PATHS` | サービス全体 |
| `POTR_BLOCK_ALL_PEERS` | 番号 | 経路 |
| 相手 | `POTR_BLOCK_ALL_PATHS` | 相手 |
| 相手 | 番号 | 特定の相手の特定の経路 |

```c
potr_block_peer node = {2, 0, NULL};         /* 固定の相手 */
potr_block_peer one = {3, 0, "192.0.2.130"}; /* 範囲のうちの 1 局 */
potr_block_peer range = {3, 0, NULL};        /* 範囲の全局 */

potr_service_block(handle, &node, POTR_BLOCK_ALL_PATHS);   /* 相手 */
potr_service_block(handle, &node, 1);                      /* 相手の 2 番目の経路 */
potr_service_block(handle, POTR_BLOCK_ALL_PEERS, 0);       /* 1 番目の経路 */
potr_service_unblock(handle, &node, POTR_BLOCK_ALL_PATHS); /* 相手の閉塞だけを解除する */
```

4 つの単位の記録は互いに独立しています。通信は、当てはまる記録が 1 つでもあれば止まります。`potr_service_unblock()` は、同じ単位の記録だけを消します。例えば、相手 2 とサービス全体を閉塞した後にサービス全体を解除しても、相手 2 の閉塞は残ります。

Table: potr_service_block と potr_service_unblock の戻り値一覧

| 戻り値 | 意味 |
|---|---|
| `POTR_OK` | 閉塞または解除した。すでに同じ単位で閉塞している場合の閉塞も含む |
| `POTR_ERR_NOT_FOUND` | 名簿にないメンバー ID、または自局を指定した。解除では、同じ単位の記録がない |
| `POTR_ERR_INVALID_ARGUMENT` | ハンドルが `NULL`、経路の番号が範囲外、アドレスを読み取れない、アドレスが名簿の範囲の外にある、または固定の相手にアドレスを付けた |
| `POTR_ERR_UNSUPPORTED` | 種別が対応していない単位である |
| `POTR_ERR_OUT_OF_MEMORY` | 閉塞で、記録を確保できない |
| `POTR_ERR_IO` | GROUP の閉塞で、時刻を取得できない。何も閉塞していない |
| `POTR_ERR_INVALID_HANDLE` | ハンドルが未登録または終了済み |
| `POTR_ERR_CANCELED` | サービスの終了処理が始まっている |
| 継続できなくなった原因のコード | サービスを継続できない。コードは [potr_service_send()](#potr_service_send-の戻り値) と同じ |

閉塞の件数に固定の上限はありません。

`potr_service_get_blocks()` は、全件数を `total` に、閉塞した順に先頭から `capacity` 件までを `items` に格納します。件数だけを調べる場合は、`items` に `NULL`、`capacity` に 0 を渡します。対応していない種別では `POTR_ERR_UNSUPPORTED`、ハンドルか `total` が `NULL` の場合と、`capacity` が 0 でないのに `items` が `NULL` の場合は `POTR_ERR_INVALID_ARGUMENT` を返します。ハンドルとサービスの状態による戻り値は、`potr_service_block()` と同じです。

#### 範囲の端局の指定

範囲のメンバーに属する端局は、いずれか 1 つの経路のアドレスで指定します。複数の経路を持つ端局では、どの経路のアドレスを指定しても、同じ端局の閉塞になります。解除も、別の経路のアドレスで行えます。一覧には、閉塞したときに指定したアドレスを格納します。

まだ接続していない端局では、指定したアドレスだけを記録します。その端局が先に別の経路から接続した場合は、指定したアドレスの経路が分かった時点で閉塞し、切断を通知します。

#### 閉塞中の動作

Table: 閉塞の単位ごとの動作 (`unicast_raw_group`)

| 動作 | サービス全体、相手 | 経路、特定の相手の特定の経路 |
|---|---|---|
| 閉塞したときの相手への通知 | FIN を送る | 送らない。相手は監視の期限で経路の断に気付く |
| 自局の利用側への通知 | 切断 (`POTR_EVENT_DISCONNECTED`) | 経路の切断。その相手の全経路を閉塞した場合は、相手の閉塞と同じく切断も通知する |
| 以後の送信 | PING とハンドシェイクを含め、何も送らない | 閉塞した経路へは何も送らない。残りの経路で送る |
| 届いたパケット | 認証の前に破棄する | 閉塞した経路に届いたものを、認証の前に破棄する |
| 個別送信 | `POTR_ERR_BLOCKED` | 残りの経路で送る |
| 全員送信 | 相手の閉塞では、その相手を対象に数えない。サービス全体の閉塞では `POTR_ERR_BLOCKED` | 残りの経路で送る |

Table: 片方向の種別での動作

| 種別と役割 | サービス全体の閉塞 | 経路の閉塞 |
|---|---|---|
| UDP の送信役 | FIN を送り、未送信のデータと再送の控えを捨てる。以後は何も送らず、届いたパケットも破棄する。再送を行う種別では、捨てた未送信のデータは [未達](#udp-の閉じる処理と結果) になる | 経路の選択から外す。全経路を閉塞すると、サービス全体の閉塞と同じ動作をする |
| UDP の受信役 | 切断を通知し、届いたパケットを破棄する。再送の要求、受信報告、ハンドシェイクを送らない | その経路だけ同じ動作をする |
| `tcp` の送信役 | FIN を送り、返信を待たずに接続を閉じる。解除するまで接続を始めない | その経路の接続を、FIN を送らずに閉じる。残りの経路で送信を続ける。全経路を閉塞すると、サービス全体の閉塞と同じ動作をする |
| `tcp` の受信役 | 接続を閉じる。待ち受けは続け、受け付けた接続をすぐに閉じる | その経路だけ同じ動作をする |

- `potr_service_block()` は、FIN を OS に渡してから戻ります。相手の応答は待ちません。接続していない相手を閉塞した場合は、FIN も切断の通知もありません。
- 送信を待っていたデータは捨てます。待ち合わせ中の送信は `POTR_ERR_BLOCKED` を返します。
- サービス全体の閉塞中の個別送信は、`peer_id` の相手があるかどうかによらず `POTR_ERR_BLOCKED` です。閉塞によって解放した範囲の端局の `peer_id` への送信も、その端局の閉塞が続く間は `POTR_ERR_BLOCKED` です。
- 送信では、引数の誤りと非対応の種別、閉塞、証明書の鍵と接続の有無の順に検査します。
- UDP の受信役の閉塞は、送信役に知らされません。
- UDP の受信役での切断の通知は、受信スレッドが閉塞を反映した時点で行います。`potr_service_block()` から最大 500 ミリ秒遅れます。
- 閉塞で破棄したパケットは、通信記録に結果 `BLOCKED` で残します ([記録の結果の値](trace-file-format.md))。

#### 解除した後の再接続

`potr_service_unblock()` は、相手に接続を求めません。通信は、解除の後の定期の PING、鍵の確立の再試行、TCP の接続によって再開します。`tcp` で再接続を無効にしている場合も、解除した後に 1 回接続を試みます。

GROUP では、`potr_peer_connect()` を呼び出すと、定期の PING や再試行の時刻を待たずに接続を始めます。接続の成立を待たずに戻り、成立は `POTR_EVENT_CONNECTED` で通知します。

Table: potr_peer_connect の戻り値一覧

| 戻り値 | 意味 |
|---|---|
| `POTR_OK` | 接続を始めた、相手の再試行を待っている、またはすでに接続している |
| `POTR_ERR_BLOCKED` | サービス全体、相手、または相手の全経路を閉塞している |
| `POTR_ERR_NOT_FOUND` | 名簿にないメンバー ID、または自局を指定した |
| `POTR_ERR_INVALID_ARGUMENT` | ハンドルまたは `peer` が `NULL`、範囲のメンバーでアドレスを省いた、またはアドレスの指定に誤りがある |
| `POTR_ERR_UNSUPPORTED` | GROUP 以外の種別で呼び出した |
| `POTR_ERR_INVALID_HANDLE` | ハンドルが未登録または終了済み |
| `POTR_ERR_CANCELED` | サービスの終了処理が始まっている |
| `POTR_ERR_OUT_OF_MEMORY` | 認識していない範囲の端局へ PING を送るための領域を確保できない |
| `POTR_ERR_IO` | 時刻を取得できない |
| 継続できなくなった原因のコード | サービスを継続できない。コードは [potr_service_send()](#potr_service_send-の戻り値) と同じ |

Table: potr_peer_connect の動作

| 認証の方式 | 動作 |
|---|---|
| 事前共有鍵方式、暗号化なし | 閉塞していないすべての経路で PING を送る。相手は、新しい相手への PING をすぐに返す |
| 証明書方式で、自局が鍵の確立を始める側 | 再試行の時刻を待たずに、鍵の確立を始める。始めた鍵の確立に相手の応答がまだない場合は、最初のパケットを送り直す |
| 証明書方式で、相手が鍵の確立を始める側 | 何も送らず、相手の次の再試行を待つ |

鍵の確立を始める側は [unicast_raw_group の証明書方式ハンドシェイク](sequence-group.md#unicast_raw_group-の証明書方式ハンドシェイク) を参照してください。

> [!NOTE]
> `unicast_raw_group` では、FIN を受けた相手が、同じセッションのパケットを監視の期限 (既定 10 秒) の間は受け入れません。閉塞してすぐに解除した場合も、再接続まで約 10 秒かかります。

### 設定検証・サービス開始・種別取得 API の戻り値

`potr_service_open()`、`potr_service_open_from_config()`、`potr_service_get_type()`、`potr_config_validate_file()`、`potr_config_list_service_ids()`、`potr_trace_config_path_derive()`、`potr_trace_config_validate_file()` では、API の呼び出し方の誤りと設定内容の誤りを結果コードで区別します。

Table: 設定検証・開始系 API の主な戻り値一覧

| 結果コード | 意味 | 返す主な API |
|---|---|---|
| `POTR_OK` | 成功 | 全 API |
| `POTR_ERR_INVALID_ARGUMENT` | NULL ポインター、未定義の役割、役割とコールバックの組み合わせ、未定義のフラグや予約値の誤り、`member_id` と `bind_addrs` の組み合わせ、最初の閉塞の一覧 (`blocks`)、`potr_service_open()` の最後の引数 (通信記録の専用ファイルのパス) の誤り | 7 関数すべて |
| `POTR_ERR_INVALID_CONFIG` | 設定ファイルの内容、設定構造体の値、または証明書と鍵の形式・組み合わせの誤り。相手へ送る証明書の一覧が 16,384 バイトを超える場合を含む | `potr_trace_config_path_derive()` 以外の 6 関数 (`potr_config_list_service_ids()` は構文とルート構造のみ) |
| `POTR_ERR_UNSUPPORTED` | 未対応の通信種別、または通信種別が対応していない単位の最初の閉塞 | `potr_service_open()`、`potr_service_open_from_config()` |
| `POTR_ERR_NOT_FOUND` | 指定したサービス ID が設定ファイルに存在しない、または最初の閉塞の相手が名簿にないか自局である | `potr_service_open_from_config()`、`potr_service_get_type()`。最初の閉塞では `potr_service_open()` も |
| `POTR_ERR_IO` | 設定ファイルや認証ファイルを開けない、読み取れない、またはアドレス解決・ソケット操作の失敗。使うアドレスとポートを、ほかのプロセスやサービスが使用している場合を含む | `potr_trace_config_path_derive()` 以外の 6 関数 |
| `POTR_ERR_OUT_OF_MEMORY` | メモリまたは内部バッファーの確保失敗 | 7 関数すべて |
| `POTR_ERR_UNKNOWN` | スレッド生成など分類不能な内部処理の失敗 | `potr_service_open()`、`potr_service_open_from_config()`、`potr_config_validate_file()` |

`potr_config_validate_file()` と `potr_trace_config_validate_file()` は、トレースへ出力せず `potr_config_validate_options::on_issue` コールバックへ誤りを渡します。`potr_config_validate_file()` は、サービス設定ファイルと、同じディレクトリにある通信記録の専用ファイルの両方を検証します。どちらの誤りかは、`potr_config_issue::file_path` で分かります。`potr_config_validate_file()` は、`on_service` コールバックへ、サービスごとの内容 (`potr_config_service_info`) を渡します。内容は、サービス ID と、送信の速さの制限で使われる値です。`potr_config_service_ids_free()` は `potr_config_list_service_ids()` が返した配列を解放します (`libporter` 内で確保するため、必ず専用関数で解放してください)。`potr_trace_config_path_free()` は `potr_trace_config_path_derive()` が返したパスを解放します。

## スレッド セーフ

各 API のスレッド セーフ性を以下に示します。

Table: porter API のスレッド セーフ性一覧

| API | スレッド セーフ | 備考 |
|---|---|---|
| `potr_service_open()` | はい | 複数スレッドから並行してハンドルを取得可 (低レベル API)。最後の引数のパス、名簿、`bind_addrs`、`blocks` の文字列は呼び出し中だけ参照する |
| `potr_service_open_from_config()` | はい (条件付き) | JSONC 解析はスレッドごとに独立した状態を使い、ほかの解析 (cJSON の直接解析を含む) と並行実行可。ロード後に `cJSON_InitHooks()` を呼ばないこと |
| `potr_service_send()` | はい (条件付き) | 同一ハンドルへの並行送信、close との並行呼び出し可 |
| `potr_service_close()` | はい (条件付き) | 受付済み操作と通知の完了を待つ。同一コールバック内からは拒否。通信記録を利用するサービスでは、記録の書き出しを最長 2 秒待つ |
| `potr_peer_disconnect()` | はい (条件付き) | close との並行呼び出しと、コールバック内からの呼び出し可 |
| `potr_service_renew_group_key()` | はい (条件付き) | close との並行呼び出しと、コールバック内からの呼び出し可。切り替えの完了を待たない |
| `potr_service_block()` | はい (条件付き) | close との並行呼び出しと、コールバック内からの呼び出し可。FIN を OS に渡してから戻る |
| `potr_service_unblock()` | はい (条件付き) | close との並行呼び出しと、コールバック内からの呼び出し可 |
| `potr_service_get_blocks()` | はい (条件付き) | close との並行呼び出しと、コールバック内からの呼び出し可 |
| `potr_peer_connect()` | はい (条件付き) | close との並行呼び出しと、コールバック内からの呼び出し可。接続の成立を待たない |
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
| `potr_service_renew_group_key()` | 通常の動作に対応 |
| `potr_service_block()` | 通常の動作に対応。切断の通知は現在のコールバックの後に実行 |
| `potr_service_unblock()` | 通常の動作に対応 |
| `potr_service_get_blocks()` | 通常の動作に対応 |
| `potr_peer_connect()` | 通常の動作に対応。接続の通知は現在のコールバックの後に実行 |

### サービスを開く API の使い分け

Table: サービス開始 API の入力と用途の使い分け

| API | 入力 | 用途 |
|---|---|---|
| `potr_service_open()` | `potr_global_config` + `potr_service_def` + `member_id` + `bind_addrs` + `blocks` + 通信記録の専用ファイルのパス | テストやプログラム的な設定構築。構成ファイル不要 |
| `potr_service_open_from_config()` | 構成ファイル パス + service_id + `member_id` + `bind_addrs` + `blocks` | 構成ファイルからサービスを開く |

`potr_service_open_from_config()` の実装は構成ファイルを解析して構造体を構築し、`potr_service_open()` と同じ処理でサービスを開きます。

#### potr_service_open() の引数

`potr_service_open()` は 11 引数です。`role` の直後が自局の `member_id`、経路ごとの `bind_addrs`、`bind_addr_count`、最初の閉塞の一覧の `blocks`、`block_count` で、最後の引数が通信記録の専用ファイルのパスです。

```c
int potr_service_open(const potr_global_config *global, const potr_service_def *service, potr_role role,
                      uint32_t member_id, const char *const *bind_addrs, size_t bind_addr_count,
                      const potr_block_entry *blocks, size_t block_count,
                      potr_recv_fn callback, potr_context **handle, const char *trace_config_path);
```

`potr_service_open_from_config()` は 10 引数で、通信記録のパスは取りません。

```c
int potr_service_open_from_config(const char *config_path, int64_t service_id, potr_role role,
                                  uint32_t member_id, const char *const *bind_addrs, size_t bind_addr_count,
                                  const potr_block_entry *blocks, size_t block_count,
                                  potr_recv_fn callback, potr_context **handle);
```

片方向の 7 種 (RAW 3 種、`unicast`、`multicast`、`broadcast`、`tcp`) と、移行の間の旧種別 (`unicast_bidir`、`unicast_bidir_n1`、`tcp_bidir`) では、`member_id` に 0 を渡し、`bind_addrs` は `NULL`、`bind_addr_count` は 0 にします。`POTR_ROLE_MEMBER`、0 以外の `member_id`、`NULL` でない `bind_addrs` は `POTR_ERR_INVALID_ARGUMENT` です。`bind_addrs` が `NULL` で `bind_addr_count` が 0 でない場合も同じです。

GROUP の種別では、`POTR_ROLE_MEMBER`、名簿に含まれる 1 以上 `UINT32_MAX` 以下の `member_id`、通知先のコールバックが必須です。この組み合わせを外れると `POTR_ERR_INVALID_ARGUMENT` です。公開している GROUP の種別は `unicast_raw_group` だけです。未実装の GROUP の種別名を設定に書くと、未知の `type` として設定エラーになります。

GROUP の種別で `bind_addrs` を渡した場合、要素数は `POTR_MAX_PATH` (8) 以下です。配列の先頭が経路 1 (`addr1`) に対応します。各要素は、同じ経路の名簿の固定アドレスまたは CIDR 範囲に含まれる IPv4 アドレスです。範囲外、解釈できないアドレス、名簿にない経路への指定は `POTR_ERR_INVALID_ARGUMENT` です。空文字列の要素は、その経路を指定しないものとして扱います。`bind_addrs` を渡し、名簿に `member_id` がない場合は `POTR_ERR_INVALID_CONFIG` です。`bind_addrs` を渡さない場合に名簿にない `member_id` をどう返すかは、公開ヘッダーが結果コードを個別に定めていません。

`blocks` には、閉塞した状態で開くための一覧を渡します。一覧の閉塞は、最初のパケットを送受信する前に効きます。閉塞しない場合は `NULL` と 0 を渡します。`NULL` と 0 以外の件数の組み合わせは `POTR_ERR_INVALID_ARGUMENT` です。一覧に誤りがあれば、`potr_service_block()` と同じコードを返し、サービスを開きません。同じ単位の重複は 1 件にまとめます。

次の例は、サービス全体を閉塞した状態で開きます。

```c
potr_block_entry initial[] = {{POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS}};

potr_service_open_from_config("porter-services.jsonc", 1001, POTR_ROLE_MEMBER, 1,
                              NULL, 0, initial, 1, on_recv, &handle);
```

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

`role` の直後に 5 引数が増える前の呼び出しとは、ソースとバイナリのどちらにも互換性がありません。次の手順で移行してください。

1. `potr_service_open()` では、`role` の直後に `member_id`、`bind_addrs`、`bind_addr_count`、`blocks`、`block_count` を足し、通信記録のパスを最後の引数のままにします。通信記録を利用しない場合、最後の引数は `NULL` です。片方向と移行の間の旧種別で、閉塞せずに開く場合は `0, NULL, 0, NULL, 0` を渡します。
2. `potr_service_open_from_config()` でも、`role` の直後に同じ 5 引数を足します。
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
| `potr_block_peer` | 閉塞と接続の対象の相手。`member_id` と、範囲の 1 局を指定する `address` (範囲の全局と固定の相手では `NULL`) |
| `potr_block_entry` | サービスを開くときに渡す閉塞の 1 件。`peer` と `path_index` |
| `potr_block_info` | `potr_service_get_blocks()` が返す閉塞の 1 件。`member_id` (全相手は 0)、`path_index` (全経路は `POTR_BLOCK_ALL_PATHS`)、`address` (指定がない場合は空文字列) |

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
| `group_key_renew_interval` | `potr_time_setting` | 一対多の送信者がグループ鍵を替える周期。`POTR_TIME_CONTROL_INHERIT` で `potr_global_config` の値を使い、`POTR_TIME_CONTROL_DISABLED` で周期の処理を止める。一対多の証明書方式以外では `POTR_TIME_CONTROL_INHERIT` を指定する |

これらのポインターおよび配列内の文字列は `potr_service_open()` の呼び出し中だけ参照し、porter は保持しません (証明書、秘密鍵、CRL は open 時に読み込みます)。一対多の送信者は、グループ鍵を替えるたびに `crl_file` を読み直します。このパスは porter が写しを持つため、呼び出し側の文字列を残す必要はありません。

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
| TCP で、送出の前にすべての path が切れた (つなぎ直した接続では送らない) | `POTR_ERR_DISCONNECTED` |
| 再送を行う UDP と TCP で、送出の前、または送信キューの空きを待つ間に、close の期限 (`close_timeout`) を過ぎた | `POTR_ERR_CANCELED` |
| `unicast_bidir` と `unicast_bidir_n1` で、宛先へ送れる経路グループがない (`unicast_bidir` で、相手の再起動を通知してから再び接続するまでの間を含む) | `POTR_ERR_DISCONNECTED` |
| `unicast_raw_group` で、宛先の peer へ送る経路が 1 つも開いていない、または証明書方式の鍵が失われた | `POTR_ERR_DISCONNECTED` |
| 送出の前に、宛先の peer を切断した、または宛先の peer 宛ての未送信のデータを捨てた | `POTR_ERR_DISCONNECTED` |
| 送出の前に、サービス全体、宛先の相手、または宛先へのすべての経路を閉塞した | `POTR_ERR_BLOCKED` |
| 再送をしない UDP で、送ろうとしたすべての経路で OS に送出を拒まれた | `POTR_ERR_IO` |
| パケットを組み立てられない、または暗号化できない | その原因の結果コード |
| フロー制御で抑制中の peer 宛ての断片を、保留する領域を確保できない | `POTR_ERR_OUT_OF_MEMORY` |

UDP の `sendto()` を OS に拒まれた場合の戻り値は、再送をするかどうかで異なります。

Table: UDP の送出の結果と戻り値

| 通信種別 | すべての経路で拒まれた | 1 つ以上の経路で送れた |
|---|---|---|
| 再送をしない UDP (`unicast_raw`、`multicast_raw`、`broadcast_raw`、`unicast_raw_group`) | `POTR_ERR_IO` | `POTR_OK` |
| 再送をする UDP (`unicast`、`multicast`、`broadcast`、`unicast_bidir`、`unicast_bidir_n1`) | `POTR_OK`。控えたデータを、相手の要求に応じて再送する | `POTR_OK` |

- 「すべての経路」は、そのパケットを送ろうとした経路のすべてです。閉塞した経路と、優先グループの選択から外れた経路は含みません。
- 分割したメッセージでは、断片のうち 1 つでもすべての経路で拒まれると `POTR_ERR_IO` です。残りの断片は送出します。同じ UDP パケットに、ほかのメッセージが載っている場合があるためです。
- OS の送信バッファーが 100 ミリ秒以内に空かなかった場合も、拒まれた場合と同じです。
- `unicast_raw_group` の全員への送信では、拒まれた相手の結果が `POTR_ERR_IO` です。全体の戻り値は、一部の相手だけが失敗した場合は `POTR_ERR_PARTIAL`、全員が失敗した場合は最初の失敗のコードです。

TCP でブロッキング送信を使わない場合も、すべての path が切れると、送信キューに残ったデータを捨てます。捨てたことは、`potr_service_close()` が `POTR_ERR_DISCONNECTED` で知らせます ([close と無効ハンドル](#close-と無効ハンドル))。

[送信の速さの制限](config.md#送信の速さの制限) により送出を遅らせた場合も、戻り値と待ち方は変わりません。送信キューが満杯になれば、非ブロッキングの送信は `POTR_ERR_FULL` を返し、ブロッキングの送信は空きを待ちます。

#### UDP の送出の失敗の診断ログ

UDP の送出を OS に拒まれると、戻り値が `POTR_OK` になる場合も、診断ログに残します。DATA のほかに、PING などの制御パケットも対象です。状態は、経路と宛先の組ごとに持ちます。

Table: 診断ログを出力する契機

| 契機 | 水準 | 内容 |
|---|---|---|
| 送れていた宛先への送出が拒まれた | WARNING | 経路、宛先、OS のエラー |
| 続けて拒まれ、OS のエラーが変わった | WARNING | 経路、宛先、新しいエラー、前の出力から拒まれた件数 |
| 同じエラーが続き、前の出力から 60 秒を過ぎた | WARNING | 経路、宛先、OS のエラー、前の出力から拒まれた件数 |
| 拒まれていた宛先へ送れた | INFO | 経路、宛先、拒まれた件数の合計 |

- 出力は、送出を契機に行います。送出がない間は、60 秒を過ぎても出力しません。
- 「前の出力から拒まれた件数」は、出力の契機になった送出を含みます。
- 1 つの経路で拒まれている宛先が 1,024 件を超えると、最後の出力が最も古い宛先の状態を捨てます。捨てた宛先への送出が再び拒まれると、拒まれ始めた場合として出力します。

### close と無効ハンドル

正常 close は受付済み操作、送信キュー、登録済み通知の完了を待って資源を回収します。  
再送を行う UDP の通信種別と TCP の close は、`close_timeout` (既定 5 秒) から決めた 1 つの期限の中で、残りの DATA の送出と、受け取りの確認を行います。期限を長くする必要がある使い方は、[閉じる処理の期限](config.md#閉じる処理の期限) を参照してください。  
[送信の速さの制限](config.md#送信の速さの制限) を設定したサービスでは、送信キューの残りの送出も上限を守るため、残りの量に応じて close が戻るまでの時間が延びます。UDP の close は、残りを送り、受け取りを確かめ終えるまで疎通確認 (PING) を続け、その後に FIN を送ります。上限が制御パケットの量より低いと、期限の中で残りを送れません ([send_rate_limit を低くするときの注意](config.md#send_rate_limit-を低くするときの注意))。  
RAW モードの close は、受け取りを確かめず、期限も使いません。残りをそのまま送り切ってから戻ります。  
進行中に別スレッドが同じハンドルを close すると `POTR_ERR_CANCELED` を返します。  
回収後の send、disconnect、close は `POTR_ERR_INVALID_HANDLE` を返し、その値を新しい接続へ再利用しません。  
close が `POTR_ERR_DISCONNECTED` または `POTR_ERR_TIMEOUT` を返した場合も、サービスは閉じ終わっており、ハンドルは終了済みです。もう一度閉じる必要はありません。  
TCP 通信種別では、close 開始時に `close_timeout` から 1 つの絶対期限を決定し、受付済み API の通信待機の回収、送信キューの排出、FIN の送信、および FIN_ACK の待機で同じ期限を共有します (段階の移行や再試行で期限を延長しません)。期限を超過した場合は、送信キューの中断と未送信データの破棄、通信待機の解除を行い、参照とスレッドをすべて回収してから `POTR_ERR_TIMEOUT` を返します。`close_timeout` が 0 の場合も、同じ期限で各待機を打ち切り、使用中の資源を回収前に解放しません。  
TCP で、相手の FIN に FIN_ACK を返した後に close すると、[相手が閉じるのを待つ](fin-ordering.md#tcp-fin_ack-を返した側は相手が閉じるまで読んでから閉じる) ため、戻るまでに最長で `close_timeout` かかることがあります。DATA を受信するだけの役割も同じです。この待機が期限を過ぎても、戻り値は変わりません。

DATA を送る役割の TCP では、close の戻り値で、サービスを開いてから送ったすべてのデータが相手に届いたかを確かめられます。  
「届いた」とは、相手の porter がメッセージを受け取り、コールバックの待ち行列に入れた時点を指します。相手のコールバックの処理が終わったことは表しません。処理の完了を確かめる必要がある場合は、アプリケーションで返信を送ります。

Table: DATA を送る役割の TCP の close の戻り値 (上の行を優先する)

| 状態 | 戻り値 |
|---|---|
| すべて届いたことを確かめる前に、`close_timeout` の期限を過ぎた | `POTR_ERR_TIMEOUT` |
| 相手の確認を受ける前に、すべての path が切れたデータがある | `POTR_ERR_DISCONNECTED` |
| 送信キューに登録したデータを、切断、閉塞、または送信を続けられない異常によって、送れずに捨てた | `POTR_ERR_DISCONNECTED` |
| 相手が先に閉じ、確認を受けていないデータがある | `POTR_ERR_DISCONNECTED` |
| 相手が、受け取ったデータを捨てた (待ち行列の容量を超えた、`max_message_size` を超えた、または展開できない) | `POTR_ERR_DISCONNECTED` |
| すべて届いたことを確かめた、または 1 件も送っていない | `POTR_OK` |

- 数える対象は、`POTR_OK` を返した送信のデータです。エラーを返した送信のデータは、その送信で失敗を知らせているため、数えません。
- 途中で接続が切れてつなぎ直しても、切れる前のデータを忘れません。失われたデータがあっても、期限の中で、残りのデータの送信と相手の確認を最後まで行ってから戻ります。
- 切断の前に届いていたデータも、届いたことを確かめる手段がないため、確かめられないデータに含みます。実際には届いていても `POTR_ERR_DISCONNECTED` を返すことがあります。
- 相手端の正常な FIN を受理済みの場合と、接続している path がない場合は、FIN を送りません。FIN_ACK 待機中に全 path が切断された場合は、期限を待たずに戻ります。
- 受信だけをする役割の close は、データの到達を戻り値に反映しません。

どの path が切れたか、どのデータが届かなかったかは、戻り値では分かりません。確かめられないデータがある場合は、診断ログに次の WARNING を出力します。

Table: 届いたことを確かめられないデータの診断ログ

| 契機 | 文言 |
|---|---|
| すべての path が切れ、確かめられないデータがある | `TCP connection lost with unconfirmed data` |
| 確かめられないデータがある状態で閉じた | `TCP close with unconfirmed data` |
| 受信側が、捨てたデータがあるため確認を返さない | `FIN_ACK withheld because received data was dropped` |

#### UDP の閉じる処理と結果

再送を行う UDP の通信種別 (`unicast`、`multicast`、`broadcast`、`unicast_bidir`、`unicast_bidir_n1`) で DATA を送るサービスの close は、残りのデータを相手の速さに合わせて送り切り、相手が最後まで受け取ったことを確かめてから戻ります。  
`POTR_OK` は、サービスを開いてから送ったデータに、porter が検出した未達がないことを表します。[戻り値に表れない欠落](#戻り値に表れない欠落) は除きます。

「受け取った」とは、TCP の「届いた」と同じく、相手の porter がメッセージをコールバックの待ち行列に入れた時点を指します。相手のコールバックの処理が終わったことは表しません。

Table: DATA を送る側の、再送を行う UDP の close の戻り値 (上の行を優先する)

| 状態 | 戻り値 |
|---|---|
| 確かめ終わる前に、`close_timeout` の期限を過ぎた | `POTR_ERR_TIMEOUT` |
| 閉じるまでに 1 回でも未達があった。または、最後まで受け取ったことを確かめられない相手がいる | `POTR_ERR_DISCONNECTED` |
| どちらにも当てはまらない、または DATA を 1 件も送っていない | `POTR_OK` |

- 未達は、サービスを閉じるまで覚えています。相手がつながり直しても、残りのデータがすべて届いても、消えません。
- 未達があっても、期限の中で、残りのデータの送信と確認を最後まで行います。
- OS の送信バッファーに空きがなく、確認の問い合わせの送出が待たされている間に期限を過ぎた場合は、残りの相手へ問い合わせずに `POTR_ERR_TIMEOUT` とします。確認が期限を超える時間は、1 回の送出の待ち (最大 100 ミリ秒) までです。
- 終了を知らせる FIN は、期限を過ぎた後も、すべての相手へ送ります。送信バッファーに空きがない場合は、1 つの相手の 1 つの経路ごとに最大 100 ミリ秒待つため、close が戻るまでの時間は、その分だけ `close_timeout` より長くなります。
- DATA を 1 件も送っていない場合は、確認も待機もしません。DATA を送らない受信役の close は、受け取りを確かめません。
- 数える対象は、`POTR_OK` を返した送信のデータです。待ち合わせを指定した送信が、送出の前にエラーを返した場合は、その送信で失敗を知らせているため、数えません。

##### 未達になる場合

Table: 閉じるまで覚えている未達

| 起きたこと | 通信種別 | 例 |
|---|---|---|
| 再送を求められたデータを、再送できなかった | 5 つの種別 | 遅いために [除外した](config.md#multicast-と-broadcast-の止める判定と除外) 受信者が、再送を求めた |
| 同じ相手が、途中のデータを飛ばして、先のデータから受け取り直した | 5 つの種別 | 受信側が、容量 (`flow_control_capacity`) を超えたデータを捨てて切断し、つながり直した |
| 受信側が、届いたデータをコールバックの待ち行列に入れずに捨てた | 5 つの種別 | `max_message_size` を超えた、展開できない、または分割されたメッセージの途中で監視の期限が切れた |
| 受け取りを確かめられないまま、相手がいなくなった | 1 対 1 の種別と `unicast_bidir_n1` のサーバー | 相手が異常終了して起動し直した |
| 待ち合わせなしの送信で受け付けたデータを、送れずに捨てた | 5 つの種別 | `unicast` のサービスを閉塞した |

受信側がデータを待ち行列に入れずに捨てた場合も、受信は続きます。後に続くメッセージは受け取れます。

> [!IMPORTANT]
> 途中に 1 回でも未達があると、数日後に閉じたときも `POTR_OK` にはなりません。次の使い方では、`POTR_OK` が返りにくくなります。
>
> - 長く動かす `multicast` と `broadcast`。受信者の 1 個が、途中で 1 回欠落しただけで当てはまります。
> - 多数の相手がつながる `unicast_bidir_n1` のサーバー。相手の 1 つが、受け取り終えずにいなくなっただけで当てはまります。遅いためにサーバーが切断した相手も含みます。

- 区切りごとに結果を知りたい場合は、区切りごとにサービスを閉じて開き直します。相手ごとの結果が必要な場合は、アプリケーションで返信を送ります。
- `multicast` と `broadcast` で、途中でいなくなった受信者の分は未達にしません。受信者は自由に加わり、離れるためです。途中から加わった受信者が、加わる前のデータを受け取っていないことも、未達にしません。

##### 相手がいなくなったとき

1 対 1 の種別と `unicast_bidir_n1` のサーバーでは、送ったデータを先頭から切れ目なく受け取ったと知らされた分だけを、受け取ったとみなします。次の表の「決める」は、そのときに確かめられていないデータが残っていれば、未達とすることを表します。

Table: いなくなったと判断するきっかけ

| きっかけ | `unicast`、`unicast_bidir` | `unicast_bidir_n1` のサーバー |
|---|---|---|
| 別の相手につながった (相手の再起動を含む) | 決める。新しい相手が、確かめた分の続きから受け取り始めた場合は、未達にしない | 新しい相手は別に数える。前の相手は、下の行のどれかで決める |
| 監視の期限 (`health_timeout`) が切れた | まだ決めない。同じ相手が戻り、続きから受け取れば、未達にしない | 決める |
| 相手が先に閉じた (FIN) | `unicast_bidir`: FIN に載る番号までを受け取ったものとする。残りは、次につながった相手の番号か、閉じる時点で決める<br>`unicast`: 受信側は閉じたことを知らせないため、監視の期限切れと同じ | FIN に載る番号までを受け取ったものとして、決める |
| 自分の側が `potr_peer_disconnect()` で切断した | 使えない | 決める |
| 遅い相手、認証の失敗が続いた相手、送出番号を使い切った相手を切断した | 対象外 | 決める |
| 自分の側が `potr_service_block()` で閉塞した | `unicast`: 送信待ちのデータは、捨てるため未達になる。送信済みの分は、解除の後に続きから受け取れば、未達にしない<br>`unicast_bidir`: 使えない | 使えない |
| 相手から何も届かない時間が `flow_control_request_lifetime` (既定 1 秒) 続き、送出上限を守らずに送信を再開した | まだ決めない | まだ決めない |

- 「続きから受け取れば、未達にしない」のは、受信側が、結合の途中の断片を捨てなかった場合に限ります。分割されたメッセージの途中で監視の期限が切れると、受信側は届いていた断片を捨てるため、未達になります。
- 分割されたメッセージの途中で、続きから受け取り始めた別の相手に替わった場合も、未達になります。メッセージの前半と後半が別の相手に届き、どちらの相手にもメッセージとして渡らないためです。
- `unicast` で受信側より先に送信を始めると、受信側が開く前に送ったデータは未達になります。

##### 閉じるときに相手を待つ条件

Table: 閉じるときの場面と動作 (未達がない場合の戻り値)

| 場面 | 動作 |
|---|---|
| 相手とつながっている | 最後まで受け取ったことを確かめて `POTR_OK`。`multicast`、`broadcast`、`unicast_bidir_n1` では、相手の全員を並行して確かめ、1 つでも確かめられなければ `POTR_ERR_DISCONNECTED` |
| 相手が何も知らせずに消えた。`unicast`、`multicast`、`broadcast` で、受信側が先に閉じた場合を含む | 相手から何も届かない時間が 1 秒続いたら、待つのをやめて `POTR_ERR_DISCONNECTED` |
| 確かめている間に、相手が先に閉じた (`unicast_bidir`、`unicast_bidir_n1`) | 相手の FIN に載る番号で、すぐに決める。最後まで受け取っていれば `POTR_OK`、いなければ `POTR_ERR_DISCONNECTED` |
| 除外した受信者がいる (`multicast`、`broadcast`) | その受信者の確認は待たない。ほかの受信者の確認が終わった時点で、最後まで受け取ったことを確かめていなければ `POTR_ERR_DISCONNECTED` |
| 受信者が 1 個も見つからない (`multicast`、`broadcast`) | 送り終えてから最大 1 秒待ち、見つからなければ `POTR_OK`。送信側は、受信者がいるべきかどうかを知らないため |
| 相手が見つからない (`unicast`) | 送り終えてから最大 1 秒待ち、見つからなければ `POTR_ERR_DISCONNECTED` |
| 相手とつながっていない (`unicast_bidir`) | 待たない。すべてのデータを確かめてあれば `POTR_OK`、なければ `POTR_ERR_DISCONNECTED` |
| つながっている相手がいない (`unicast_bidir_n1`) | 待たずに `POTR_OK` |
| サービスを閉塞している、または、異常によりサービスを継続できない | 待たない。すべてのデータを確かめてあれば `POTR_OK`、なければ `POTR_ERR_DISCONNECTED` |

表の 1 秒は、`flow_control_request_lifetime` の既定の値です。設定を変えると、待つ時間も変わります。

##### 届いていても POTR_ERR_DISCONNECTED になる場合

送信側が、届いたことを知る機会のない場合です。

Table: 届いていても `POTR_ERR_DISCONNECTED` になる場合

| 通信種別 | 場合 |
|---|---|
| 1 対 1 の種別 | 相手が、受け取ったことを知らせる前にいなくなった。損失がなければ、届いてから約 200 ミリ秒と往復の時間の間に限る (既定の設定) |
| 1 対 1 の種別 | 送った直後に、`potr_peer_disconnect()` や `potr_service_block()` を呼んだ |
| `unicast_bidir_n1` のサーバー | 相手が異常終了してすぐに起動し直し、前の相手へ送ったデータを、起動し直した相手が受け取った |
| 5 つの種別 | 閉じるとき、または相手がいなくなる前に、通信が途切れていて、受け取ったという知らせが失われた |
| `unicast`、`multicast`、`broadcast` | サービスを閉塞したまま、または閉塞を解除した直後に閉じた |
| 5 つの種別 | 送出上限を守らずに送っている間に、受信側の再送の要求とデータが行き違った。除外した受信者、最初の知らせが届く前の受信者、1 秒何も届かなかった相手が当てはまる |
| `multicast`、`broadcast` | 除外した受信者が、閉じる直前に追い付いた |
| `multicast`、`broadcast` | 受信者が、受け取り終えていなくなり、監視の期限が切れる前に閉じた |

##### 戻り値に表れない欠落

`multicast` と `broadcast` では、close が `POTR_OK` を返しても、次の欠落が残ることがあります。1 対 1 の種別と `unicast_bidir_n1` では残りません。すべての受信者に届いたことを確かめる必要がある場合は、アプリケーションで返信を送ります。

- 途中でいなくなった受信者の分。動いていても、送信者への知らせが監視の期限 (`health_timeout`) の間届かなかった受信者を含みます。
- パケットが 1 つも届いていない受信者と、送信者への知らせがまだ届いていない受信者の分。1 件だけ送ってすぐに閉じ、その 1 件が失われた場合が当てはまります。
- 受信報告を送らない構成 (`health_interval` が無効) の受信者の分。再送できなかった場合だけ、戻り値に表れます。

##### 診断ログ

close の戻り値が `POTR_ERR_DISCONNECTED` または `POTR_ERR_TIMEOUT` の場合は、次の WARNING を 1 回出力します。

```text
potr_service_close: service_id=6001 UDP close with unconfirmed data (unconfirmed=2 undelivered=1 result=-20)
```

- `unconfirmed` は、閉じるときに確かめる相手のうち、最後まで受け取ったことを確かめられなかった相手の数です。
- `undelivered` は、閉じるまでに 1 回でも未達があれば 1、なければ 0 です。回数や相手の数ではありません。

未達は、起きた時点でも WARNING を出力します。いつ、どの相手で起きたかを調べるために使います。再送できなかった場合は `NACK seq=... -> REJECT`、ほかの場合は次の形です。

```text
undelivered[service_id=6001]: peer=3 reason=peer_gone confirmed=4990 next=5001
```

Table: `reason` の値

| 値 | 起きたこと |
|---|---|
| `peer_gone` | 受け取りを確かめられないまま、相手がいなくなった |
| `skipped` | 相手が、途中のデータを飛ばして受け取り直した。または、届いたデータを待ち行列に入れずに捨てた |
| `dropped` | 受け付けたデータを、送れずに捨てた |

`skipped` の原因は、受信側の診断ログの WARNING で調べます。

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
