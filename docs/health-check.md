# PING ヘルス チェック設計まとめ

porter フレームワークにおける potr_type ごとの PING 送出ロジック、マルチパスごとの振る舞い、タイムアウト検出方式を整理します。PONG (PING 応答) は存在しません。片方向 type 1-6 は有効な `PING` / `DATA` 受信をヘルス チェック信号として扱い、送信側は `health_interval` ごとに PING を送信します。`unicast`、`multicast`、`broadcast` は DATA の送信中も送信し、RAW の 3 種は DATA の送信中は送信しません。`unicast_raw_group` (type 11) では、各局が相手ごとに一定の周期で PING を送り、有効な `PING` / `DATA` の受信をヘルス チェック信号として扱います。双方向 type 7-10 は PING 応答ベースで path logical を判定し、service / peer の `CONNECTED` はその OR で決まります。

## 概要

ヘルス チェックは PING パケット (`POTR_FLAG_PING`) の送出、双方向系における通信経路オープン時の割り込み送出、双方向系におけるパス受信状態変化時の割り込み送出、およびタイムアウト超過時の切断検出から成ります。非 TCP は 1 サービスにつき 1 本の health スレッドを使い、type 8 と type 11 はその 1 本が全 peer を順に処理します。TCP は path ごとに 1 本の tcp_health スレッドを使います。potr_type によって送出側と検出側の担当が異なります。

## potr_type ごとの振る舞い

次の表は各 potr_type の概要をまとめたものです。

Table: potr_type ごとの PING 送出とタイムアウト検出動作

| potr_type | 値 | PING 送出 | タイムアウト検出 |
|---|---|---|---|
| UNICAST_RAW | 1 | SENDER (health スレッド) | RECEIVER 側 (有効な PING / DATA の受信タイムアウト) |
| MULTICAST_RAW | 2 | SENDER (health スレッド) | RECEIVER 側 (有効な PING / DATA の受信タイムアウト) |
| BROADCAST_RAW | 3 | SENDER (health スレッド) | RECEIVER 側 (有効な PING / DATA の受信タイムアウト) |
| UNICAST | 4 | SENDER (health スレッド) | RECEIVER 側 (有効な PING / DATA の受信タイムアウト) |
| MULTICAST | 5 | SENDER (health スレッド) | RECEIVER 側 (有効な PING / DATA の受信タイムアウト) |
| BROADCAST | 6 | SENDER (health スレッド) | RECEIVER 側 (有効な PING / DATA の受信タイムアウト) |
| UNICAST_BIDIR | 7 | 両端 (health スレッド) | 両端 (PING 受信タイムアウト) |
| UNICAST_BIDIR_N1 | 8 | サーバー (全ピア宛) + クライアント (サーバー宛) | 両端・ピア単位 (PING 受信タイムアウト) |
| TCP | 9 | 両端 (tcp_health スレッド・パスごと) | 両端 (PING 受信タイムアウト) |
| TCP_BIDIR | 10 | 両端 (tcp_health スレッド・パスごと) | 両端 (PING 受信タイムアウト) |
| UNICAST_RAW_GROUP | 11 | 全局 (health スレッド・固定間隔。切断を通知した後の固定の相手にも送出) | 全局・ピア単位 (有効な PING / DATA の受信タイムアウト) |

## 設定パラメーター

```text
udp_health_interval : 正の時間幅文字列または "disabled"。UDP 系 PING 送信間隔。
udp_health_timeout  : 時間幅文字列または "disabled"。UDP 系タイムアウト。RECEIVER 側で判定。
tcp_health_interval : 正の時間幅文字列または "disabled"。TCP 系 PING 送信間隔。
tcp_health_timeout  : 時間幅文字列または "disabled"。TCP 系 PING 受信タイムアウト。両端で判定。
```

時間幅は `ns`、`us`、`ms`、`s` を付けて指定します。`0s` は受け付けません。  
サービス定義の `health_interval` と `health_timeout` は、省略または `inherit` でグローバル値を使用し、`disabled` でそのサービスの監視を無効にします。

有限の時間幅には、OS の単発待機上限を設定値の上限として適用しません。長い待機は複数回の OS 待機に分けて処理します。  
グローバル `tcp_health_timeout` は、TCP の RECEIVER が接続直後の最初のパケットを待つ時間 (3 倍) にも使うため、3 倍を有限の時間幅として表せる値に限ります。範囲外の場合、サービス開始時に設定エラー (`POTR_ERR_INVALID_CONFIG`) を返します。サービスの `health_timeout` 上書きは、この初回先読み待機に影響しません。詳細は [設定ファイル](config.md) の「設定エラーの条件」を参照してください。

## PING パケット構造

`flags` フィールドに `POTR_FLAG_PING` をセットし、`ack_num` は常に 0 とします (双方向 UDP の応答では要求の `seq_num` をセットします)。

実装箇所は `packet.c` の `potr_internal_packet_build_ping()` です。

### PING ペイロード (パス受信状態)

PING パケットのペイロードには自端の各パス PING 受信状態を `POTR_MAX_PATH` (= 8) バイトで格納します。各バイトがパス インデックス順に対応します。

Table: PING ペイロードにおけるパス受信状態の値と定義

| 値 | 定数 | 意味 |
|---|---|---|
| `0` | `POTR_PING_STATE_UNDEFINED` | 不定 (片方向通信 / まだ有効な PING / DATA 未受信) |
| `1` | `POTR_PING_STATE_NORMAL` | 正常 (ヘルス チェック信号を継続受信中) |
| `2` | `POTR_PING_STATE_ABNORMAL` | 異常 (PING 途絶・タイムアウト) |

片方向通信 (type 1-6) と `UNICAST_RAW_GROUP` (type 11) では受信状態を相手へ返さないため、送出される PING ペイロードは全バイト `UNDEFINED` のままです。一方、受信側ローカルの `path_ping_state[]` は有効な `PING` または `DATA` を受けると `NORMAL` に更新されます。双方向通信 (type 7-10) は実際の PING 受信状態を格納します。

受信側は PING 受信時にペイロードを `remote_path_ping_state[]` に保存します (type 11 は保存しません)。これにより双方向通信の両端が相手の往復疎通状態を把握できます。

`path_ping_state[]` の更新タイミングは次のとおりです。

- `thread_recv_update_path_health()` (`thread/thread_recv_session.c`): 片方向 type 1-6 では有効な PING / DATA 受信時、双方向 type 7 では PING 受信時に `POTR_PING_STATE_NORMAL` に設定します。
- `thread_recv_update_path_health()` (`thread/thread_recv_session.c`): type 8 で PING 受信時、type 11 で有効な PING / DATA 受信時に、ピアごとの状態を `POTR_PING_STATE_NORMAL` に設定します。
- `thread_recv_health_check_service()` / `thread_recv_health_check_peers()` (`thread/thread_recv_health.c`): パス タイムアウト時に `POTR_PING_STATE_ABNORMAL` に設定します。
- TCP PING 受信時: `POTR_PING_STATE_NORMAL` に設定します。
- TCP PING タイムアウト時: `POTR_PING_STATE_ABNORMAL` に設定します。
- セッション DISCONNECTED 発火時 / TCP 切断時: 全パスを `POTR_PING_STATE_UNDEFINED` にリセットします。
- 双方向 UDP (type 7, 8) の有効な REJECT / 通知キューの容量超過時: 全パスを `POTR_PING_STATE_UNDEFINED` にリセットします。

双方向 UDP (type 7, 8) では、PING の受信、状態を変える有効な REJECT、通知キューの容量超過で `path_ping_state[]` が変わると health スレッドを起こし、更新後の状態を含む割り込み PING を送ります。状態が変わらない REJECT と FIN の発火では、この起床を要求しません。TCP の PING 受信、PING タイムアウト、切断には既存の TCP 用の経路を使います。  
起床要求は `health_mutex[path_idx]` の下で保留フラグ (`health_send_pending[path_idx]`) として保持します。health スレッドは待機復帰時に `health_running[path_idx] == 0` (停止優先) を先に確認し、継続時は保留フラグを消費してから経路状態を読み取ります。これにより、状態読み取り後から次の待機開始前に届いた要求や、要求消費後に届いた要求を取りこぼさず次の送信へ反映します。`health_mutex` と `health_wakeup` はスレッド停止時に破棄せず、すべての起床元スレッドの停止完了後にコンテキスト資源解放で破棄します。

## 回線確立 (CONNECTED) 検出

`POTR_EVENT_CONNECTED` の発火条件は通信形態によって異なります。

Table: 通信形態ごとの CONNECTED イベント発火条件

| 通信形態 | CONNECTED の発火条件 |
|---|---|
| 片方向 (type 1-6) | いずれかの path logical が 0->1 になったとき |
| `UNICAST_RAW_GROUP` (type 11) | 対象のピアで有効な PING または DATA を最初に 1 回受信し、いずれかの path logical が 0->1 になったとき (往復確認は待たない) |
| 双方向 UDP (type 7, 8) | `path_ping_state[k] == NORMAL` かつ `remote_path_ping_state[k] == NORMAL` の path が 1 本以上になったとき (相手の PING を受信している経路に相手の有効な `DATA` が届き、`remote_path_ping_state[k]` が `UNDEFINED` の場合も `NORMAL` とみなす) |
| TCP (type 9, 10) | `tcp_conn_fd[k]` 有効かつ `path_ping_state[k] == NORMAL` かつ `remote_path_ping_state[k] == NORMAL` の path が 1 本以上になったとき |

双方向 UDP では、`path_ping_state[k]` と `remote_path_ping_state[k]` の双方が `POTR_PING_STATE_NORMAL` である経路が 1 本以上存在するときに CONNECTED を発火します。これは「自端と相手端の双方が相手の PING を正常受信済みである」ことを意味し、往復疎通が確認できた時点で CONNECTED となります。  
加えて、自分が相手の PING を受信している経路 (`path_ping_state[k] == POTR_PING_STATE_NORMAL`) に相手の有効な `DATA` が届き、相手がその経路を受信できていないと通知していなければ (`remote_path_ping_state[k] == POTR_PING_STATE_UNDEFINED`)、相手の受信状態を `POTR_PING_STATE_NORMAL` とみなして CONNECTED にし、`POTR_EVENT_CONNECTED` を通知してから `DATA` を配送します。相手が `DATA` を送れるのは相手が CONNECTED のときだけであるため、有効な `DATA` の到着が往復の疎通の証拠になります。なお、相手が受信できていないと通知している経路 (`remote_path_ping_state[k] == POTR_PING_STATE_ABNORMAL`) では、片方向だけ到達している経路を接続とみなさないため、この判定を行いません。

TCP はコネクション確立 (accept / connect 完了) だけでは CONNECTED を発火しません。接続直後に送る bootstrap PING に対する応答 PING を受信し、そのペイロード中の `remote_path_ping_state[]` に `POTR_PING_STATE_NORMAL` を確認した時点で CONNECTED となります。つまり TCP 双方向でも「自端が PING を送信し、相手端がその受信結果を返信し、それを受信する」往復完了が初回 CONNECTED の条件です。

片方向 type 1-6 では、PING ヘルス チェックが無効 (最終的な `health_interval = 0`) でも有効な `DATA` を受信すれば CONNECTED が発火します。open 直後の即時 PING は送信しないため、初回 CONNECTED は「最初の有効 DATA」または「最初の通常 PING」受信時に成立します。双方向 UDP (type 7, 8) は PING が送出されないと CONNECTED が発火しません。

双方向 UDP では、以下の順序でハンドシェイクが完了して CONNECTED が発火します。

1. 自端が PING 送出を開始する (ペイロードは全パス `UNDEFINED`)。通信経路オープン時は最初のスリープをスキップして即座に送出するため、最大 `health_interval` を待たずに相手端へ PING が到着します。
2. 相手端が自端の PING を受信し、`path_ping_state` を `NORMAL` に更新します。
3. 相手端が `path_ping_state` 変化に反応して割り込み PING を送出する (変化がなければ次の定周期 PING まで待つ)。
4. 自端がその PING を受信し、ペイロードに `NORMAL` を確認して CONNECTED を発火します。
5. 先に CONNECTED になった自端が直後に `DATA` を送った場合、相手端は手順 2 で `path_ping_state` が `NORMAL` になっている経路にその有効な `DATA` が届き、相手がその経路を受信できていないと通知していなければ (`remote_path_ping_state == UNDEFINED`)、`remote_path_ping_state` を `NORMAL` とみなして `POTR_EVENT_CONNECTED` を通知してから `DATA` を配送します (自端からの割り込み PING が先に届いた場合は、その PING のペイロードで `NORMAL` を確認して CONNECTED を発火します)。

双方向 UDP では、この往復 PING が接続確立そのものです。実効 `health_interval = 0`、または `udp_health_interval = 0` かつサービス側で `health_interval` を上書きしない構成では初回 PING が送信されないため、CONNECTED は成立しません。

片方向通信では手順 2-3 に相当する往復が不要で、有効な `PING` または `DATA` の受信で即 CONNECTED となります。

実装箇所は `thread/potr_recv_thread.c` / `thread/potr_connect_thread.c` の path logical 同期処理、`potr_path_event.c`、および双方向 UDP の `DATA` による判定を行う `thread/thread_recv_window.c` の `thread_recv_window_accept_outer()` と `thread/thread_recv_session.c` の `thread_recv_infer_remote_path_state_from_data()` です。

## 接続状態別の実装

本節では、各通信種別について「CONNECTED 前」「CONNECTED 後」の実装を整理します。

- CONNECTED 前: `POTR_EVENT_DATA` は発火しません。
- CONNECTED 後: `DATA` を配送できます。
- CONNECTED の定義: 片方向 (type 1-6) と `UNICAST_RAW_GROUP` (type 11、ピア単位) はいずれかのパスで有効な `PING` または `DATA` を受信した時点、双方向 UDP (type 7-8) は `path_ping_state[k] == POTR_PING_STATE_NORMAL` の経路について、受信 `PING` ペイロード内の `remote_path_ping_state[k]` に `POTR_PING_STATE_NORMAL` を確認した時点、または同経路に相手の有効な `DATA` が届き `remote_path_ping_state[k]` が `POTR_PING_STATE_UNDEFINED` であり `POTR_PING_STATE_NORMAL` とみなした時点、TCP (type 9-10) は bootstrap PING に対する応答 `PING` のペイロード内に `POTR_PING_STATE_NORMAL` を確認した時点

### type 1-6: UNICAST_RAW / MULTICAST_RAW / BROADCAST_RAW / UNICAST / MULTICAST / BROADCAST

Table: 片方向通信 (type 1-6) の接続状態別の実装

| 状態 | 実装 |
|---|---|
| CONNECTED 前 | `PING` は health スレッドが、`unicast`、`multicast`、`broadcast` では最後の PING から、RAW の 3 種では「最後の PING または有効 DATA 送信」から、`health_interval` 経過したときに送信します。open 直後の即時 PING はありません。`potr_service_send()` は通常どおり `DATA` を送信キューへ格納します。受信側は最初の有効な `PING` または `DATA` を受理した時点で `health_alive == 1` になり、`POTR_EVENT_CONNECTED` を発火します。 |
| CONNECTED 後 | 受信側が `health_alive == 1` を維持して `DATA` を配送します。 |
| CONNECTED 解除 | `health_timeout` 超過、`FIN` 受信、`REJECT` 受信、より新しいセッションの受信 (相手の再起動) で `health_alive == 0` に戻り、以後は再び CONNECTED 前と同じ扱いになります。RAW 系で届かない通番を飛ばした場合は、`POTR_EVENT_DISCONNECTED` に続けて `POTR_EVENT_CONNECTED` を発火し、`health_alive == 1` に戻ります。 |
| potr_event 順序 | 初回の有効 `DATA` を受理した場合も、先に `POTR_EVENT_CONNECTED` を発火してから `POTR_EVENT_DATA` を配送します。 |

### type 7: UNICAST_BIDIR

Table: UNICAST_BIDIR (type 7) の接続状態別の実装

| 状態 | 実装 |
|---|---|
| CONNECTED 前 | `PING` は両端が送信します。`potr_service_send()` は `health_alive == 0` の間 `POTR_ERR_DISCONNECTED` を返します。受信側は `health_alive == 0` の間 `DATA` を配送しません。ただし、自分が相手の `PING` を受信している経路 (`path_ping_state[k] == POTR_PING_STATE_NORMAL`) に相手の有効な `DATA` が届き、相手がその経路を受信できていないと通知していなければ (`remote_path_ping_state[k] == POTR_PING_STATE_UNDEFINED`)、`thread_recv_window_accept_outer()` (`thread/thread_recv_window.c`) から呼ぶ `thread_recv_infer_remote_path_state_from_data()` (`thread/thread_recv_session.c`) が `remote_path_ping_state[k]` を `POTR_PING_STATE_NORMAL` とみなして `POTR_EVENT_CONNECTED` を通知し、その後で `DATA` を配送します。 |
| CONNECTED 後 | `health_alive == 1` になり、`potr_service_send()` が成功します。受信側も `DATA` を配送します。 |
| CONNECTED 解除 | `health_timeout` 超過、`FIN` 受信、状態を変える `REJECT`、通知キューの容量超過、より新しいセッションの受信 (相手の再起動) で `health_alive == 0` に戻り、以後は再び CONNECTED 前と同じ扱いになります。相手の再起動では、新しいセッションの `DATA` が相手の `PING` より先に届いた場合に、その経路の `PING` も受信したものとみなします。相手が `DATA` を送れるのは、新しいセッションで自分の `PING` を受信した後だけであるためです。 |
| potr_event 順序 | `POTR_EVENT_CONNECTED` 前に `POTR_EVENT_DATA` は発火しません。 |

### type 8: UNICAST_BIDIR_N1

Table: UNICAST_BIDIR_N1 (type 8) の接続状態別の実装

| 状態 | 実装 |
|---|---|
| CONNECTED 前 | サーバー/クライアントとも `PING` を送信します。`peer_id` 指定送信は `peer->health_alive == 0` の間 `POTR_ERR_DISCONNECTED` を返します。`POTR_PEER_ALL` は接続済み peer が 0 件なら `POTR_ERR_DISCONNECTED` を返します。受信側は `peer->health_alive == 0` の間 `thread_recv_slot_deliver_payload_elem()` (`thread/thread_recv_slot.c`) で `DATA` を配送しません。未知 peer の初回 `DATA` では peer を生成せずに破棄し、初回 `PING` でのみ peer slot と session 状態を生成します。生成済みの peer について、自分が相手の `PING` を受信している経路 (`path_ping_state[k] == POTR_PING_STATE_NORMAL`) に相手の有効な `DATA` が届き、相手がその経路を受信できていないと通知していなければ (`remote_path_ping_state[k] == POTR_PING_STATE_UNDEFINED`)、`thread_recv_window_accept_outer()` (`thread/thread_recv_window.c`) から呼ぶ `thread_recv_infer_remote_path_state_from_data()` (`thread/thread_recv_session.c`) が `remote_path_ping_state[k]` を `POTR_PING_STATE_NORMAL` とみなして `POTR_EVENT_CONNECTED` を通知し、その後で `DATA` を配送します。 |
| CONNECTED 後 | 対象 peer の `health_alive == 1` になり、その peer に対する送受信が有効になります。 |
| CONNECTED 解除 | ピア単位で `health_timeout` 超過、`FIN` 受信、状態を変える `REJECT`、通知キューの容量超過時に `peer->health_alive == 0` となります。`FIN` とタイムアウトでは `potr_internal_peer_free()` でピアを削除し、REJECT と容量超過では受信セッション状態を破棄します。以後はその peer を未接続として扱い、再接続は再度 `PING` 起点で行います。 |
| potr_event 順序 | `POTR_EVENT_CONNECTED` 前に `POTR_EVENT_DATA` は発火しません。未知 peer の初回 `DATA` でも peer table は前進しません。 |

### type 9-10: TCP / TCP_BIDIR

Table: TCP / TCP_BIDIR (type 9-10) の接続状態別の実装

| 状態 | 実装 |
|---|---|
| CONNECTED 前 | TCP 接続確立後に各 path が bootstrap PING を送信し、その応答 `PING` の `remote_path_ping_state[]` に `POTR_PING_STATE_NORMAL` が載ると論理 CONNECTED へ遷移します。`health_interval > 0` の場合のみ tcp_health スレッドが定周期 `PING` を送信します。`potr_service_send()` は `tcp_active_paths == 0` または `health_alive == 0` の間 `POTR_ERR_DISCONNECTED` を返します。受信側は `health_alive == 0` の間 `thread_recv_slot_deliver_payload_elem()` (`thread/thread_recv_slot.c`) で `DATA` を破棄します。 |
| CONNECTED 後 | `health_alive == 1` になり、`potr_service_send()` が成功します。受信側も `DATA` を配送します。送信スレッドは各 path へ `DATA` を書き込む前に、その path で相手端へ通知済みの経路状態が現在と同じかを確かめ、異なれば最新の経路状態を載せた `PING` を先に書き込みます。TCP はストリーム内の順序を保つため、相手端は `DATA` より先に `PING` を処理して CONNECTED になり、CONNECTED 前の破棄で `DATA` を失いません。 |
| CONNECTED 解除 | path ごとの PING タイムアウトや TCP 切断で `tcp_active_paths` が減少し、全 path が失われると connect スレッドが `health_alive == 0` に戻して `POTR_EVENT_DISCONNECTED` を発火します。加えて正常 close では、recv スレッドが protocol-level `FIN` を受信して最後の DATA をコールバックの待ち行列に入れた後に `FIN_ACK` を返信し、ほかの path を含むすべての接続を終えてから `POTR_EVENT_DISCONNECTED` を発火します。以後は再び CONNECTED 前と同じ扱いになり、再接続後に `PING` 交換で CONNECTED へ復帰します。 |
| potr_event 順序 | `POTR_EVENT_CONNECTED` 前に `POTR_EVENT_DATA` は発火しません。 |

### type 11: UNICAST_RAW_GROUP

Table: UNICAST_RAW_GROUP (type 11) の接続状態別の実装

| 状態 | 実装 |
|---|---|
| CONNECTED 前 | 各局は、サービスを開いた直後から、固定の相手と認識済みの範囲の端局へ `PING` を送信します。`potr_service_send()` は、固定の相手へは未接続でも送信します。まだ認識していない範囲の端局は、送信の対象にできません。証明書方式では、鍵を確立していない相手への `PING` を送信せず、`DATA` の送信は `POTR_ERR_DISCONNECTED` を返します。 |
| CONNECTED 後 | 対象のピアの `peer->health_alive == 1` を維持し、そのピアからの `DATA` を配送します。送信の可否は変わりません。 |
| CONNECTED 解除 | ピア単位で、`health_timeout` 超過、`FIN` 受信、より新しいセッションの受信 (相手の再起動)、認証の失敗の基準への到達、閉塞で `peer->health_alive == 0` に戻ります。閉塞している相手には、`PING` も `DATA` も送りません。それ以外の解除では、固定の相手への `PING` と `DATA` の送信は続けます。証明書方式で `FIN` を受けた後だけは、鍵を確立し直すまで送信できません。認証の失敗で受信を止めた場合も送信できません (事前共有鍵方式ではサービスを開き直すまで、証明書方式では鍵を確立し直すまで)。届かない通番を飛ばした場合は、`POTR_EVENT_DISCONNECTED` に続けて `POTR_EVENT_CONNECTED` を発火します。 |
| potr_event 順序 | 初回の有効 `DATA` を受理した場合も、先に `POTR_EVENT_CONNECTED` を発火してから `POTR_EVENT_DATA` を配送します。 |

## potr_event 順序

全通信種別で、未接続中の `DATA` は最終配送段の `health_alive` または `peer->health_alive` 判定で遮断されます。

- type 1-7, 9-10: `thread_recv_slot_deliver_payload_elem()` (`thread/thread_recv_slot.c`) が `health_alive == 0` の間 `DATA` を破棄します。
- type 8, 11: `thread_recv_slot_deliver_payload_elem()` (`thread/thread_recv_slot.c`) が `peer->health_alive == 0` の間 `DATA` を破棄します。
- したがって、アプリ コールバックとして `POTR_EVENT_CONNECTED` 前に `POTR_EVENT_DATA` は発火しません。

双方向 UDP (type 7, 8) では、通信種別とサービス上書きを解決した最終的な `health_interval = 0` の場合は CONNECTED が成立しないため、`POTR_EVENT_DATA` も発火しません。

## UDP 系ヘルス チェック

### PING 送出 (health スレッド)

`potr_health_thread.c` の `health_thread_func()` が非 TCP 用の共有 health スレッドとして動作します。片方向 type 1-6 は open 直後の即時 PING を行わず、最初の PING も `health_interval` 経過後に送信します。DATA の送信中の扱いは、次の「DATA の送信中の PING」のとおりです。双方向 UDP (`UNICAST_BIDIR`, `UNICAST_BIDIR_N1`) では従来どおり `health_interval` 周期で送信し、`path_ping_state[]` が変化した場合にも条件変数 wakeup により即時送出されます。ここで `health_interval = 0` になると health スレッド自体が起動しないため、双方向 UDP の初回 CONNECTED に必要な PING 送信も始まりません。

非 N:1 モード (UNICAST_RAW / MULTICAST_RAW / BROADCAST_RAW / UNICAST / MULTICAST / BROADCAST / UNICAST_BIDIR) の処理は次のとおりです。

1. 送信期限を評価します。`unicast`、`multicast`、`broadcast` は経路ごとに「最後の PING の送信時刻 + `health_interval`」、RAW の 3 種は経路ごとに「最後の PING と最後の有効 DATA の送信時刻の新しいほう + `health_interval`」、双方向 type 7 は定周期 `health_interval` です。
2. 送信ウィンドウから `next_seq` を取得します。
3. `potr_internal_packet_build_ping()` で PING パケットを構築します。
4. 送出対象の経路それぞれで UDP 共通送信ヘルパー (`potr_internal_udp_sendto()` / `cplat_socket_watch_sendto()`) を実行します (片方向では期限を迎えた経路、双方向では全経路)。
5. 暗号化有効時は `POTR_FLAG_ENCRYPTED` を付与して GCM 認証タグを追加します。

#### DATA の送信中の PING

Table: 片方向の通信種別ごとの、DATA の送信中の PING

| 通信種別 | DATA の送信中の PING | 理由 |
|---|---|---|
| `unicast`、`multicast`、`broadcast` | `health_interval` ごとに送る | 大きいパケットを受け取れない受信者も、小さい PING で送信者を知り、受信報告を返せるようにするため |
| `unicast_raw`、`multicast_raw`、`broadcast_raw` | 送らない | 受信報告がなく、届いていない DATA があっても、受信者には接続中に見えるため |

RAW の 3 種では、送信スレッドが各経路へ外側 DATA パケットを実送出した時点で、その経路の最終 DATA 送信時刻を更新します (`potr_service_send()` の API 成功時ではありません)。DATA が流れない経路では、経路ごとの判定により、`health_interval` ごとに PING が送出されます。  
`unicast`、`multicast`、`broadcast` では、DATA の送信時刻を記録しません。`health_interval` を無効にした場合は、どの種別でも PING を送りません。

N:1 モード (UNICAST_BIDIR_N1 のサーバー側) の処理は次のとおりです。

1. ピア テーブルからアクティブな各ピアを巡回します。
2. ピアごとに `potr_internal_packet_build_ping()` でパケットを構築します。
3. ピアごとに全パスへ UDP 共通送信ヘルパー (`potr_internal_udp_sendto()` / `cplat_socket_watch_sendto()`) を実行します。

GROUP (UNICAST_RAW_GROUP) の処理は次のとおりです。

1. サービスを開いた直後に 1 回送信し、以後は `health_interval` ごとの予定の時刻に送信します (`health_wait_group_ping_due()`)。予定の時刻は送信の完了によらず一定の間隔で進めるため、`DATA` の送信の有無で周期は変わりません。経路のタイムアウトの検出時、証明書方式のハンドシェイクの完了時、接続していない相手からの受信時、`potr_peer_connect()` の呼び出し時は、予定の時刻を変えずに即時に送信します。
2. ピア テーブルから、固定の相手 (切断を通知した後を含む) と認識済みの範囲の端局を巡回します。証明書方式で鍵を確立していない相手と、閉塞している相手には送信しません。
3. ピアごとに `potr_internal_packet_build_ping()` でパケットを構築します。ペイロードは全バイトが `UNDEFINED` です。
4. 相手のアドレスが分かっていて、自局のソケットを開いている、閉塞していない全パスへ、相手ごとの鍵で封緘して送信します。

サービス全体または経路の閉塞中は、片方向の種別でも、閉塞しているパスへ `PING` を送信しません。

### PING 受信時の処理 (受信スレッド)

UNICAST_BIDIR_N1 (type 8) は `thread_recv_sync_path_state()` (`thread/thread_recv_session.c`) でそのピアを alive 状態にします。ギャップがある場合は NACK を優先送出します。

片方向 UDP (type 1-6) は有効な `PING` または `DATA` を受信すると最終受信時刻を更新し、タイムアウト計測をリセットします。`UNICAST_RAW_GROUP` (type 11) は、ピアごとに、有効な `PING` または `DATA` の受信で最終受信時刻を更新します。接続中の相手の `PING` には返信しません。接続していない相手から有効な `PING` または `DATA` を受け取った場合だけ、その相手へ `PING` を 1 回すぐに送ります。返さないと、相手は自局の次の周期の `PING` が届くまで接続を通知できず、`potr_peer_connect()` で接続を求めた場合も、`health_interval` だけ待つことになるためです。双方向 UDP (type 7, 8) は PING 受信時のみ更新します。

RAW 系 (type 1, 2, 3, 11) のギャップ検出時は NACK を送信せず、`reorder_timeout` だけ待ち、届かない通番を飛ばして `POTR_EVENT_DISCONNECTED` と `POTR_EVENT_CONNECTED` を発火します。セッションは変えません。UNICAST / MULTICAST / BROADCAST (type 4, 5, 6) のギャップ検出時は NACK を送出して再送を要求します。MULTICAST / BROADCAST では複数受信者の NACK が集中しないよう、送出タイミングに `reorder_timeout` の 100〜200% のジッタを付加します。

### タイムアウト検出 (受信スレッド)

受信スレッド (`recv_thread_func()`) は、`cplat_socket_watch_wait_readable_multi()` とサービス共通の解除オブジェクト (`recv_cancel`) を使って非ブロッキング待機します。サービス終了時は `recv_cancel` を通知して待機を即時解除するため、待機の上限に依存して停止が遅れません。  
また、待機から戻るたびに受信期限を `thread_recv_health_check_service()` (1:1) または `thread_recv_health_check_peers()` (N:1) で確認し、N:1 モードでは遅いピアの猶予時間の判定 (`thread_recv_health_check_slow_peers()`) も実行します。無受信の検出の遅れは、1 回の待機の上限を超えません。ただし、ほかの相手や経路のパケットが届き続けている場合は、届いているパケットを読み終えるまでの時間が加わります (「[届いているパケットを読み終えてからの判定](#届いているパケットを読み終えてからの判定)」を参照)。  
1 回の待機の上限は、次の条件を上から順に適用して決めます。

Table: 受信スレッド (`recv_thread_func()`) の待機の上限を決める条件

| 条件 (`recv_thread_func()` 内の適用順) | 対象となる構成 | 待機の上限 [ms] |
| --- | --- | --- |
| 受信期限の監視 | 受信者、`unicast_raw_group` の各局、または `unicast_bidir` で `health_timeout > 0` の場合 | `max(health_timeout / 3, 100)` (`health_timeout < 300` のときは `100` が下限) |
| (受信期限を監視しない場合) | `health_timeout == 0`、または `unicast_bidir` 以外の送信者 | `500` |
| 欠番を待つ期限 | 欠番を待っている間だけ (`reorder_timeout` の実効値が 0 でない構成) | 上の値と「最も早い期限 − 現在時刻」の小さいほう |
| 再送を待つ期限と、NACK を送り直す時刻 | 再送をする UDP の通信種別で、先頭の欠番の再送を待っている間だけ (`health_timeout` が無効の構成を含む。詳細は [プロトコル仕様](protocol.md#再送を待つ期限) を参照) | 上の値と「最も早い時刻 − 現在時刻」の小さいほう。期限を過ぎてから切断するまでは `0` |
| 監視の期限の後の、届いているパケットの読み取り | `health_timeout` を過ぎた相手または経路について、届いているパケットを読み終えるのを待っている間だけ | `0` |
| 遅いピアの猶予時間の判定 | `unicast_bidir_n1` のサーバーで、ほかのピアへの送信を妨げている遅いピアが残っている場合 (`thread_recv_health_check_slow_peers()` が返す次の判定予定時刻が現在時刻より後の場合) | 上の値と「次の判定予定時刻 − 現在時刻」の小さいほう (判定間隔の上限は `POTR_INTERNAL_FLOW_RECHECK_MS` = 50) |
| 証明書の認証 | 証明書方式 (`POTR_AUTH_CERT`) で認証する場合 | 上の値と `100` の小さいほう |
| 受信報告の送信の時刻 | 片方向通常モードの受信者で、受信報告を送る構成 (実効の `health_interval` が 0 でない) であり、次の受信報告の予定時刻 (`next_report_ms`) が現在時刻より後の場合 | 上の値と「次の報告予定時刻 − 現在時刻」の小さいほう |
| `multicast` と `broadcast` の送信側の監視の時刻 | `multicast` または `broadcast` の送信者で、次の監視対象一覧の送出予定時刻 (`flow_monitor_next_ms`) が現在時刻より後の場合 (詳細は [設定仕様](config.md#multicast-と-broadcast-の監視対象) および [プロトコル仕様](protocol.md#監視対象の一覧のパケット) を参照) | 上の値と「次の送出予定時刻 − 現在時刻」の小さいほう |
| フロー制御パケットを送出する受信側の要求の間隔 | フロー制御パケットを送出する受信側 (`flow_control != NULL`。容量が 0 でない、または OS の受信バッファーに基づく送出上限を使う受信側) の場合 (詳細は [設定仕様](config.md#再送周期と有効期限) および [設定仕様](config.md#os-の受信バッファーに基づく送出上限) を参照) | 上の値と `flow_control_request_interval` の小さいほう |

`health_timeout` が 300 [ms] 未満の場合は、待機の上限の下限 (100 [ms]) が適用され、待機の上限が `health_timeout` の 3 分の 1 より長くなります。  
N:1 モードでほかのピアへの送信を妨げている遅いピアが記録されている間は、`thread_recv_health_check_slow_peers()` が次の判定予定時刻 (判定間隔の上限 `POTR_INTERNAL_FLOW_RECHECK_MS` = 50 [ms]) を返すため、待機の上限が短縮されます。妨げが記録されているピアがない間は 0 を返し、待機の上限には影響しません。  
`ctx->flow_control` は、容量 (`flow_control_capacity`) が 0 でも、OS の受信バッファーに基づく送出上限を使う受信側では確保されます。  
この送出上限は既定で有効のため、既定の構成の UDP の受信側 (RAW を除く) は、フロー制御を設定していなくても、待機の上限が `flow_control_request_interval` (既定 200 [ms]) になります。

タイムアウト判定は CLOCK_MONOTONIC を使用します。

片方向 UDP (type 1-6) と `UNICAST_RAW_GROUP` (type 11) は「最後に有効な PING / DATA を受信した時刻」を、双方向 UDP / TCP (type 7-10) は「最後に PING を受信した時刻」をタイムアウトの根拠とします。RAW 系も非 RAW 系も同じ `last_recv_ts` / `path_last_recv_ts` を参照する点は共通です。

#### 届いているパケットを読み終えてからの判定

UDP では、`health_timeout` を過ぎても、その時点で OS の受信バッファーに届いているパケットを読み終えるまでは、切断と経路の断のどちらも確定しません。  
受信スレッドの処理が遅れると、相手の PING がソケットに届いているのに、まだ読んでいないことがあるためです。

1. `health_timeout` を過ぎた時点で、経路ごとに、読み終える位置を決めます。位置は、それまでに読んだ量に、受信バッファーの大きさを加えた値です。
2. ソケットが空になるか、決めた位置まで読むと、その経路を読み終えたと判定します。読み終えるまでの間、受信スレッドは待機しません。
3. 読んだパケットによって最後の受信の時刻が更新され、`health_timeout` を過ぎていない状態に戻れば、切断しません。
4. 読み終えても `health_timeout` を過ぎたままの場合に、切断または経路の断を確定します。相手全体の期限では、受信したことのない経路も含めて、すべての経路を読み終えるのを待ちます。

相手が止まり、どの経路にもパケットが届いていない場合は、ソケットが空であることをすぐに確認できるため、検出の時間は変わりません。  
ほかの相手や経路のパケットが届き続ける場合も、待つのは受信バッファー 1 杯分を読む時間までです。

次の場合は、相手が動作していても切断します。

- 受信バッファーがあふれて DATA を失い、相手が再送できない場合。REJECT による切断です。
- 双方向の通信種別と `unicast_raw_group` で、受信側のプロセス全体が `health_timeout` より長く止まった場合。相手が、受信側の PING の途絶によって切断します。

読み終える位置の考え方は、[再送を待つ期限](protocol.md#再送を待つ期限) と同じです。

#### 判定の手順

1:1 モードの判定は次のとおりです。以降の「超過」は、届いているパケットを読み終えた後も `health_timeout` を過ぎていることを表します。

1. パスごとに `path_last_recv_ts[i]` から経過時間を算出します。
2. `health_timeout` 超過でそのパスの `peer_port[i]` をクリアします。
3. 全体 (`last_recv_ts`) が `health_timeout` を超過すると `health_alive = 0` にして `POTR_EVENT_DISCONNECTED` を発火し、受信ウィンドウをリセットします。

N:1 モードの判定は次のとおりです。

1. ピアごとにパス タイムアウトを確認します。
2. ピア全体がタイムアウトしたら `POTR_EVENT_DISCONNECTED` を発火し、`potr_internal_peer_free()` でピアを削除します。

GROUP (`unicast_raw_group`) は N:1 モードと同じくピアごとに判定しますが、次の点が異なります。

1. 接続中でないピアも、最後の有効な受信から `health_timeout` を過ぎた時点で解放します。証明書方式でハンドシェイクを終えて接続を通知する前の相手が該当し、ハンドシェイクの完了の時点から数えます。
2. 接続中でないピアの解放では、`POTR_EVENT_DISCONNECTED` を通知しません。接続を通知する前の相手には、対応する接続の通知がないためです。
3. 範囲の端局は、ピアを削除し、`EXPIRED` の記録を残します。固定の相手は、ピア、`peer_id`、受け取った最大の番号を残し、受信の状態だけを解放します。認証の方式によらず、証明書方式の鍵と未送信の DATA も残し、送信と PING を続けます。証明書方式の開始側は、いまの鍵で送りながら、`health_interval` ごとにハンドシェイクをやり直します。
4. FIN を保留している相手は、期限切れではなく FIN として終えます。詳細は [FIN 待ち合わせ仕様](fin-ordering.md) を参照してください。

## TCP 系ヘルス チェック

### PING 送出 (tcp_health スレッド)

`potr_health_thread.c` の `tcp_health_thread_func()` がパスごと (`path_idx`) に独立して起動します。TCP では SENDER / RECEIVER を問わず全ロールで、`health_interval > 0` の場合のみ起動します。接続直後の初回 PING は connect/accept 側が bootstrap PING として即座に送出し、`path_ping_state[]` が変化した場合は `health_interval > 0` のとき全 tcp_health スレッドを即時起床させます。`health_interval = 0` のときは recv 側が状態変化を検知した path から直接 PING を返信し、bootstrap ハンドシェイクを完了させます。

1. 接続直後に bootstrap PING を 1 回送信します。
2. `health_interval > 0` の場合のみ、`tcp_conn_fd[path_idx]` を確認してから `ctx->health_interval` 周期で送信します。

### タイムアウト検出 (recv スレッド)

UDP 系と同様に受信スレッドが判定します。TCP の両端がそれぞれ独立してタイムアウトを検出します。

1. 受信ループは、`cplat_socket_watch_wait_readable_multi()` と接続世代ごとの解除オブジェクト (`tcp_conn_cancel[path_idx]`) で非ブロッキング待機し、フレームの途中であっても待機上限ごとに監視処理と解除確認を行います。`health_interval > 0 && health_timeout > 0` の場合は最大 `min(health_timeout, 1000)` [ms]、`flow_control != NULL` の場合は `flow_control_request_interval` との小さいほうを待機上限とし、どちらも無効な場合は無期限 (`cplat_timespan_infinity()`) で待機します。TCP の通信種別は OS の受信バッファーに基づく送出上限の対象外 (`resolve_receive_buffer_percent()` が割合を 0 にする) のため、TCP の受信側で `flow_control` が確保されるのは、容量 (`flow_control_capacity`) が 0 でない場合だけです。
2. PING を受信するたびに `tcp_last_ping_recv_ms[path_idx]` を現在時刻で更新します。
3. `cplat_monotonic_time_now()` で得た現在時刻 `- tcp_last_ping_recv_ms[path_idx] > ctx->health_timeout` を超過するとタイムアウトと判定します。
4. タイムアウト時は対象世代へ閉じる要求 (`potr_internal_tcp_conn_request_close()`) を発行して受信ループを終了します。受信スレッドが直接ソケットを閉じず、所有者である接続管理スレッドが受信・ヘルス チェックの終了待ちと送信完了の確定後に detach と close を行います。
5. connect スレッド (`potr_connect_thread.c`) が世代を解放し、`tcp_active_paths` をデクリメントして再接続ループへ遷移します。

DATA パケットの受信は `tcp_last_ping_recv_ms` をリセットしません。`health_interval > 0` の場合は PING は DATA 送信とは独立して定周期送出されるため、PING の到達有無のみで接続状態を判定できます。`health_interval = 0` の場合は bootstrap PING のみで CONNECTED を確立し、その後の timeout 監視は行いません。

## 受信報告による片方向の経路状態の把握

片方向・一対多の送信者が優先グループの選択に必要な経路ごとの到達状態を知るため、通常モードの `unicast`、`multicast`、`broadcast` の受信者は受信報告 (`POTR_FLAG_REPORT`) を送信します (RAW モードの受信者は送信しません)。

### 受信報告の送出 (受信者側)

- 受信者は実効 `health_interval` ごとに、受信者が保持する全経路から送信者のアドレスとポートへ `POTR_FLAG_REPORT` を送出します。
- `multicast` と `broadcast` では、複数の受信者からの報告が送信者へ同時に集中しないよう、各回の送出間隔を `health_interval` の 100%〜150% の範囲でばらつかせます (乱数生成には cplat の乱数 API を使用します)。
- ペイロードには `POTR_MAX_PATH` バイト (8 バイト) の自端の経路受信状態 (`POTR_PING_STATE_*`) を格納します。暗号化有効時は PING と同じくペイロードを暗号化し、ヘッダー全体を AAD として保護します。

### 受信者の管理と到達判定 (送信者側)

- 送信者は、受信報告のヘッダーに含まれるセッション識別子 (`session_id`、`session_tv_sec`、`session_tv_nsec` の組) で受信者を識別し、受信者ごとの経路状態を保持します。
- 保持できる受信者数の上限は既存の `max_peers` (既定値 1,024) であり、上限を超えた受信者の報告はログに記録して破棄します。
- 全経路から受信報告が実効 `health_timeout` の間届かない受信者は、離脱したものとして管理から外し、到達判定から除きます。
- 受信者の経路状態は、報告の到着時刻とペイロード内容から PING と同じ規則 (`POTR_PING_STATE_NORMAL`、`POTR_PING_STATE_ABNORMAL`、`POTR_PING_STATE_UNDEFINED`) で更新します。
- 一対多 (`multicast`、`broadcast`) では、報告中の全受信者について、そのグループに届く経路が 1 つ以上あるときにグループを到達可能と判定します。
- 片方向の送信者は、受信報告から得た経路状態を優先グループの選択にのみ使用し、`POTR_EVENT_PATH_*` イベントでは通知しません。

## マルチパス (最大 8 パス) の振る舞い

全 potr_type でパスは最大 8 (`POTR_MAX_PATH`) まで設定できます。

UDP 系の処理は次のとおりです。

- PING は優先グループにかかわらず全グループの全パス (`k = 0 〜 n_path - 1`) に対して送出します (待機グループの監視を含む)。
- パスごとに最終受信時刻 (`path_last_recv_ts[k]`) を独立して追跡します。
- 特定パスのみタイムアウトした場合はそのパスの `peer_port[k]` だけをクリアし、他のパスの通信は継続します。
- 全パスが揃ってタイムアウト (= 全体タイムアウト) になった場合に `POTR_EVENT_DISCONNECTED` を発火します。

TCP 系の処理は次のとおりです。

- パスごとに独立した tcp_health スレッドが起動し、PING を送出します。
- `tcp_last_ping_recv_ms[path_idx]` をパスごとに追跡し、recv スレッドが PING 受信タイムアウトを検出します。
- タイムアウト時はそのパスのソケットのみ閉じ、他のパスに影響しません。

## 実装ファイル早見表

Table: 死活監視機能の実装ファイルと関数一覧

| 機能 | ファイル | 関数 |
|---|---|---|
| PING パケット構築 | `protocol/packet.c` | `potr_internal_packet_build_ping()` |
| UDP PING 送出 | `thread/potr_health_thread.c` | `health_thread_func()` |
| TCP PING 送出 | `thread/potr_health_thread.c` | `tcp_health_thread_func()` |
| UDP タイムアウト検出 (1:1) | `thread/thread_recv_health.c` | `thread_recv_health_check_service()` |
| UDP タイムアウト検出 (N:1) | `thread/thread_recv_health.c` | `thread_recv_health_check_peers()` |
| N:1 遅いピアの猶予時間判定と切断 | `thread/thread_recv_health.c` | `thread_recv_health_check_slow_peers()` |
| TCP タイムアウト検出 | `thread/potr_recv_thread.c` | `tcp_recv_thread_func()` 内 |
| 双方向 UDP の DATA による接続確立判定の呼び出し | `thread/thread_recv_window.c` | `thread_recv_window_accept_outer()` |
| 双方向 UDP の DATA による相手経路状態の推定 | `thread/thread_recv_session.c` | `thread_recv_infer_remote_path_state_from_data()` |
| health スレッド起動/停止 | `thread/potr_health_thread.h` | `potr_internal_health_thread_start/stop()` |
| tcp_health スレッド起動/停止 | `thread/potr_health_thread.h` | `potr_internal_tcp_health_thread_start/stop()` |
