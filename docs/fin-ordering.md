# FIN / FIN_ACK 待ち合わせ仕様

porter フレームワークにおける FIN パケットと DATA パケットの順序保証、および TCP close 完了待ちの仕組みを説明します。

## 背景

UDP では `sendto()` 完了は OS の送信バッファーへの書き込み完了を意味し、受信側への到達順序や受信アプリケーションの処理完了は保証しません。

従来の FIN 待ち合わせはこの問題に対するもので、最後の DATA より FIN が先着しても、受信ウィンドウが追い付くまで `DISCONNECTED` を遅延して後着 DATA を受け入れ続けます。

一方 TCP はストリーム順序自体は保証しますが、`potr_service_close()` がソケットを即 close すると、

```text
potr_service_send() 完了
→ 送信スレッドが tcp_write_path() を完了
→ sender が potr_service_close() で close
→ receiver 側 callback より先に切断処理へ進む
```

という競合が起こりえます。

そのため、TCP では protocol-level の `FIN` / `FIN_ACK` を用いて「送ったすべての DATA を、receiver 側がコールバックの待ち行列に入れるまで」を close の成功の条件にしています。

## 保証粒度

本仕様が保証するのは次の時点までです。

- receiver 側での `recv_window` からの最終 DATA の pop
- 復号および展開の完了
- メッセージをコールバックの待ち行列に入れること

この時点を「届いた」と呼びます。再送を行う UDP の通信種別の「受け取った」も、同じ時点を指します。以下は保証対象外です。

- `potr_recv_fn(POTR_EVENT_DATA)` の呼び出しと復帰 (return)。待ち行列に入れたメッセージは、コールバックを担うスレッドが順に渡します
- アプリケーション callback 内部で起動した非同期処理の完了
- callback 後の外部 I/O 完了
- N:1 の `potr_peer_disconnect()` 側完了通知

## 送信側

### UDP: FIN target を使った遅延切断

`potr_service_close()` の `send_fin()` / `potr_internal_peer_send_fin()` は、現セッションで DATA を 1 件以上送信している場合のみ `POTR_FLAG_FIN_TARGET_VALID` を立てて `ack_num` に `send_window.next_seq` を設定します。

```text
FIN.flags   = FIN | FIN_TARGET_VALID
FIN.ack_num = send_window.next_seq
```

DATA を 1 件も送信していない場合は no-data FIN とし、`FIN_TARGET_VALID` を付けません。TCP の `potr_service_close()` が送る FIN には、DATA を 1 件も送信していない場合も付けます。

`unicast_bidir` と `unicast_bidir_n1` の FIN は、`seq_num` に、FIN を送る側が次に受け取る通番を載せます。途中のデータを利用者へ渡せなかったことがある場合は、最初に渡せなかった通番を載せます。FIN を受けた側は、この番号の手前までの DATA を、相手が受け取ったものとします ([双方向 UDP の FIN に載せる番号](protocol.md#双方向-udp-の-fin-に載せる番号))。

### UDP: 受け取りを確かめてから FIN を送る

再送を行う UDP の通信種別の、DATA を送る側の `potr_service_close()` は、次の順序で動作します。1 から 5 は、`close_timeout` から決めた 1 つの期限で打ち切ります。

```text
1. 新規 potr_service_send() を禁止し、受付済みの API が戻るのを待つ
2. send_queue drain を待つ (送出上限、抑制の要求、除外の判定を守る)
3. 番号付きの問い合わせ [seq_num=send_window.next_seq] を送信
4. 相手の全員から、send_window.next_seq までを受け取ったという範囲の通知を待つ
5. 届かなければ、間隔を延ばしながら 3 を繰り返す
6. ヘルス チェック スレッドを停止
7. FIN を送信
8. 受信スレッド、送信スレッドを停止
9. 戻り値を決めて、診断ログを出力
```

- FIN を送る前に確かめるのは、FIN を受けた相手が、足りない DATA の再送を求めても、応じる側がすでに終了していることがあるためです。
- 確かめている間も、受信と再送を続けます。最後の DATA が失われた場合は、相手が問い合わせの番号で欠番に気付き、再送を求めます。
- 確かめている間に双方向の相手から FIN を受けた場合は、FIN の `seq_num` で、受け取りを決めます。両端が同時に閉じた場合も、互いに相手が閉じるのを待ちません。
- DATA を 1 件も送っていない場合は、3 から 5 を行いません。DATA を送らない受信役と RAW モードも同じです。RAW モードは、期限も使いません。
- 確かめられなかった場合と、期限を過ぎた場合も、FIN を送ってから終了します。

待つ相手の条件と戻り値は、[公開 API](api.md#udp-の閉じる処理と結果) を参照してください。

### 閉塞による FIN: 完了目標を付けない

`potr_service_block()` で通信が全経路で止まる場合は、FIN を送ってから通信を止めます。この FIN には、DATA を送信していても `FIN_TARGET_VALID` を付けません。閉塞する側は未送信のデータと再送の控えを捨て、以後の再送の要求にも応じないため、受信側に DATA を待たせないようにするためです。

- 相手の全経路を 1 本ずつ閉塞した場合は、最後の経路を閉塞する直前に、その経路で FIN を送ります。
- TCP では、FIN を送った後に、FIN_ACK を待たずに接続を閉じます。一部の経路だけを閉塞した場合は、FIN を送らずに接続だけを閉じます。TCP の FIN は、受信側で全経路の切断として扱うためです。
- 片方向の受信役は、閉塞しても FIN を送りません。

### TCP: close 時に FIN_ACK を待つ

TCP (`POTR_TYPE_TCP` / `POTR_TYPE_TCP_BIDIR`) の送信側 `potr_service_close()` は次の順序で動作します。

```text
1. close_requested = 1 にして新規 potr_service_send() を禁止
2. tcp_health スレッドを停止
3. send_queue drain を待つ
4. FIN[target_valid, ack_num=send_window.next_seq] を送信
5. FIN_ACK[ack_num=FIN.ack_num] を待機
6. FIN_ACK 受信後に connect thread / socket teardown
```

FIN は、接続しているすべての経路へ送ります。1 本以上の経路で送れれば、残りの経路で送れなくても、FIN_ACK を待ちます。相手は、最初に届いた FIN だけを処理し、FIN_ACK をすべての経路へ返すためです。

待機時間は global 設定 `close_timeout` で制御します。タイムアウト時は強制 close を行い `POTR_ERR_TIMEOUT` を返します。

次の場合は、手順 4 と 5 を行いません。

- 相手の正常な FIN を先に処理した
- 接続している経路がない
- サービスを閉塞している

### TCP: close の戻り値の決定

`potr_service_close()` は、手順 5 が終わった後に、次の順で戻り値を 1 か所で決めます。相手が先に FIN を送った場合も同じです。  
どちらの端が先に閉じたかは、自局の FIN を書く前に相手の FIN を処理したかで決まり、両端が `potr_service_close()` をほぼ同時に呼び出した場合も同じです。

1. FIN_ACK を受けないまま、いずれかのスレッドが期限で待機または書き込みを打ち切った場合は `POTR_ERR_TIMEOUT`
2. 届いたことを確かめられないデータがある場合は `POTR_ERR_DISCONNECTED`
3. どちらでもない場合は `POTR_OK`

確かめられないデータの有無は、次の 2 つの記録で判断します。どちらも `send_window_mutex` で保護します。

Table: 届いたことを確かめるための記録

| 記録 | 1 にする契機 | 0 に戻す契機 |
|---|---|---|
| `tcp_has_unconfirmed` (いまの接続に、確認を待つデータがある) | メッセージの最後の断片まで、いまの接続に書いた | 期待する FIN_ACK を受けた。すべての経路が切れた |
| `has_undelivered` (確かめられなくなったデータがある) | `tcp_has_unconfirmed` が 1 のまま、すべての経路が切れた。待ち合わせなしの送信のデータを、送れずに捨てた。書き終えたことを記録する前に、その接続が切れた | 戻さない |

待ち合わせありの送信で、送れずに捨てたデータは、送信がエラーを返すため記録しません。

## 受信側

### FIN をペンディングしてウィンドウ追い付きを待つ

受信側は UDP/TCP 共通で `POTR_FLAG_FIN_TARGET_VALID` の有無により動作を分岐します。

```text
FIN.flags に FIN_TARGET_VALID がない
  → 即 DISCONNECTED (TCP では、先に FIN_ACK を返す)

FIN.flags に FIN_TARGET_VALID があり recv_window.next_seq == FIN.ack_num
  → 即 DISCONNECTED (TCP では、先に FIN_ACK を返す)

FIN.flags に FIN_TARGET_VALID があり recv_window.next_seq != FIN.ack_num
  → pending_fin = true, fin_target_seq = FIN.ack_num
  → セッション状態はリセットしない
  → 後着 DATA で next_seq が追い付くのを待つ
```

`pending_fin` 中は、通常モードでは、既存の NACK / REJECT / reorder timeout の仕組みがそのまま働きます。

RAW モードでは再送がないため、`FIN.ack_num` を送信済みの終わりとみなし、その手前までの DATA を、途中の欠番と同じく `reorder_timeout` の時間だけ待ちます。監視 (`health_timeout`) を無効にしていても待ち終えます。  
届かなければ、欠落の位置の切断と接続を通知してから、FIN による切断を通知します。

```text
最後の 11 番が失われたまま、FIN (ack_num = 12) が届いた場合に、利用側へ届く順

DATA 10 -> DISCONNECTED -> CONNECTED -> DISCONNECTED
           (欠落の位置)                 (相手の終了)
```

### TCP: DISCONNECTED の直前に FIN_ACK を返信

TCP では `pending_fin` が解消された時点、または完了目標のない FIN / 追い付き済み FIN を受けた時点で、receiver は `FIN_ACK` を返信してから `POTR_EVENT_DISCONNECTED` を発火します。

```text
receiver:
  FIN target 到達
  → FIN_ACK 送信
  → ほかの経路の接続も終える
  → POTR_EVENT_DISCONNECTED
  → current session をリセット
  → 相手が閉じるまで読み、ソケットを閉じる
```

このため sender 側の `potr_service_close()` は、receiver 側がすべてのメッセージを待ち行列に入れた後に close 成功へ進みます。receiver 側の callback の完了は待ちません。

受信側サービス自体は auto-close しません。TCP セッションだけを閉じ、listen / accept は継続します。

### TCP: FIN_ACK を返した側は、相手が閉じるまで読んでから閉じる

TCP のソケットを、未読のデータを残して閉じるか、閉じた後にデータが届くと、接続がリセットされます。相手が送り続けている間に FIN_ACK を返してすぐに閉じると、相手が FIN_ACK を失い、すべてのデータが届いていても、届いたことを確かめられないことがあります。  
そのため、FIN_ACK を返した側は、すべての経路のソケットを、相手が閉じるまで読んで捨ててから閉じます。

Table: FIN と FIN_ACK を処理した側と、ソケットの閉じ方

| 処理した内容 | ソケットの閉じ方 |
|---|---|
| 相手の FIN を処理して FIN_ACK を返した | 相手が閉じるまで読んでから閉じる |
| 待っていた FIN_ACK を受けた | 相手が閉じるのを待たずに閉じる |
| 相手の FIN に FIN_ACK を返し、待っていた FIN_ACK も受けた (両端が同時に閉じた) | 後に処理したほうの行に従う |
| 完了目標のない FIN (閉塞) を処理した | 相手が閉じるのを待たずに閉じる。閉塞する側は、FIN_ACK を待たずに自分から閉じるため |

両端が同時に閉じた場合も、互いに相手が閉じるのを待つことはありません。FIN_ACK を先に受けた側が、後から相手の FIN を処理して読み始めても、その相手はすでに FIN_ACK を返しているため、待っていた FIN_ACK を受けた時点ですぐに閉じます。

次のいずれかの場合は、相手が閉じていなくても、読むのをやめて閉じます。

- 読み始めてから `close_timeout` が経過した。`0s` の場合は、読まずに閉じる
- 自局の `potr_service_close()` の期限に達した。`potr_service_close()` を呼び出しただけでは、読むのをやめない
- 経路を閉塞した
- サービスを続けられない異常 (`fatal_error`) が起きた

ソケットを読むのは、その経路を有効な経路の数から除いた後です。最後の経路では、接続の終わりを確定した後になります。切断の通知と、待ち合わせありの送信の結果は、相手が閉じるのを待たずに返ります。その経路での次の接続は、読み終えてから始めます。

### TCP: 捨てたデータがある場合は FIN_ACK を返さない

受信側は、いまの接続で受け取った DATA を待ち行列に入れずに捨てた場合、そのことを `tcp_recv_data_dropped` に記録します。  
記録がある接続で FIN を処理するときは、FIN_ACK を返さずに、すべての経路の接続を閉じます。送信側は、確認を受けないまま接続が切れるため、`POTR_ERR_DISCONNECTED` を返します。

Table: DATA を捨てる契機と、接続の扱い

| 契機 | 接続の扱い |
|---|---|
| 待ち行列の容量を超えた | すべての経路の接続を閉じる |
| `max_message_size` を超えた | 接続を続け、FIN を受けたときに確認を返さない |
| 展開できない | 接続を続け、FIN を受けたときに確認を返さない |
| 論理 CONNECTED の前に届いた、または先頭の断片がない | 接続を続け、FIN を受けたときに確認を返さない |
| 通知の領域を確保できないなど、サービスを続けられない異常 (`fatal_error`) が起きた | 受信を終える。別の経路で FIN を処理する場合も、確認を返さない |

- 記録は、すべての経路が切れて次の接続が始まるときに 0 に戻します。サービスを続けられない異常は `fatal_error` で判定し、サービスを閉じるまで 0 に戻りません。
- 自局の `potr_service_close()` が FIN_ACK を待っている場合も、接続を閉じます。両端が互いに確認を返さずに待ち続けることを防ぐためです。

### TCP: FIN の後に、ほかの経路に残ったフレーム

TCP では、同じ DATA と FIN をすべての経路へ送ります。ある経路で FIN を処理した時点で、ほかの経路には、同じセッションの PING、DATA、FIN が未処理のまま残っている場合があります。  
これらを処理すると、切断の後に、同じセッションの接続、DATA、切断をもう一度通知することになります。そのため、FIN を処理した経路を含むすべての経路の接続を、次のとおり扱います。

Table: FIN を処理した時点の状態と、すべての経路の接続の扱い

| 自局の状態 | すべての経路の接続 | 残ったフレームの扱い |
|---|---|---|
| `potr_service_close()` が FIN_ACK を待っていない | すぐに終える。FIN_ACK を返した場合は、[相手が閉じるまで読んでから閉じる](#tcp-fin_ack-を返した側は相手が閉じるまで読んでから閉じる) | 処理せずに捨てる |
| `potr_service_close()` が FIN_ACK を待っている (両端が同時に閉じた) | `potr_service_close()` が待機を終えるまで残す | FIN_ACK だけを処理し、残りを破棄する。通信記録の結果は `SESSION` |

- 両端が同時に閉じた場合は、FIN を処理した経路も読み続けます。先に閉じると、経路が 1 本の場合に相手の FIN_ACK を読めず、すべてのデータが届いていても、届いたことを確かめられないためです。
- どの経路の FIN_ACK でも、`potr_service_close()` の待機を終えられます。
- FIN_ACK だけを処理する接続は、FIN を処理した時点の接続の世代 (`tcp_conn_generation[]`) で見分けます。つなぎ直した接続は世代が変わるため、破棄の対象になりません。
- 通常の終了では、完了目標までの DATA がそろってから FIN を処理するため、DATA を失いません。閉塞による FIN には完了目標がないため、ほかの経路に残った DATA は配信しません。

## 暗号化時の nonce 規約

暗号化パケット (FIN および FIN_ACK を含む) の nonce は 12 バイトで、構成は以下です。

```text
[session_id: 4B NBO][tx_counter: 8B NBO]
```

FIN、FIN_ACK のいずれのパケットも送出ごとに `tx_counter` を採番し、96 バイトのヘッダー全体を AAD として保護します。

## シーケンス

### UDP: FIN が DATA より先着する場合

```text
送信側                受信側
DATA[seq=N] ------ (遅延)
FIN[target_valid, ack_num=N+1] -> next_seq != N+1
                                   -> pending_fin=true
(後から到着)
DATA[seq=N] --------> pop -> callback(DATA)
                        next_seq == N+1
                        -> DISCONNECTED
```

### TCP: sender close 完了待ち

```text
sender                         receiver
DATA[seq=N] ----------------> pop -> コールバックの待ち行列に入れる
FIN[target_valid, ack_num=N+1] -> pending または即時解消
                                 target 到達
                                 -> FIN_ACK[ack_num=N+1]
FIN_ACK 受信
→ potr_service_close() 成功
→ socket teardown
```

### 完了目標のない FIN

```text
FIN.flags = FIN
FIN_TARGET_VALID なし
→ TCP では FIN_ACK を返信
→ receiver は即 DISCONNECTED
```

TCP で完了目標のない FIN は、閉塞による FIN だけです。

## エッジ ケース

Table: FIN 順序制御のエッジ ケースと解消パス

| シナリオ | 解消パス |
|---|---|
| 欠番 DATA が後着 | `potr_internal_window_recv_push()` → `slot_drain_recv_window()` 末尾で `pending_fin` 解消 |
| UDP で送信側が NACK に REJECT で応答 | `thread_recv_fin_fire()` で FIN を直ちに発火して解消 |
| 通常モードの `reorder_timeout` タイムアウト | NACK を再送し、欠番 DATA の後着、REJECT、再送を待つ期限、またはヘルス チェックで解消 |
| UDP の通常モードで、再送が届かないまま期限を過ぎた | `thread_recv_fin_fire()` で FIN を発火して解消。期限は [再送を待つ期限](protocol.md#再送を待つ期限) を参照 |
| RAW モードで、保留中の FIN が待つ DATA が届かない | 途中の欠番も末尾の欠落も、`reorder_timeout` の経過で飛ばす。届いている DATA を、欠落の位置の切断と接続の通知を挟んですべて配信してから、FIN による切断を通知する |
| RAW モードで、保留中の FIN の待機が終わる前に監視の期限が切れた | 届いている DATA と欠落の位置を同じ形で通知してから、1 回だけ切断を通知する。`unicast_raw_group` では、期限切れではなく FIN のセッションとして記録する |
| RAW モードの 1 対 1 で、何も受け取っていないセッションから FIN だけが届いた | `reorder_timeout` だけ DATA を待ち、届かなければ、欠落を通知せずに受信の状態を初期化する。失った DATA の位置が決まらないため |
| `unicast_raw_group` で、受信ウィンドウの基点が決まる前に FIN が届いた | 待つ対象の DATA が分からないため、保留せずに FIN として終える |
| TCP close wait 中に FIN_ACK 未着 | `close_timeout` 超過で強制 close、`potr_service_close()` は `POTR_ERR_TIMEOUT` |
| TCP で、確認を受ける前にすべての経路が切れた (つなぎ直した場合を含む) | `potr_service_close()` は、残りのデータの送信と確認を行ってから `POTR_ERR_DISCONNECTED` |
| TCP で、相手の FIN を先に処理し、確認を受けていないデータがある | FIN を送らずに `POTR_ERR_DISCONNECTED` |
| TCP で、FIN_ACK を返した後も、相手が接続を閉じない | `close_timeout` まで読んで捨ててから、ソケットを閉じる |
| TCP で、受信側が受け取った DATA を捨てた後に FIN を処理した | FIN_ACK を返さずに、すべての経路の接続を閉じる。送信側は `POTR_ERR_DISCONNECTED` |
| TCP で送信を続けられない異常が起き、送信できなかったデータがある | 残ったデータを送らずに破棄し、`potr_service_close()` は `POTR_ERR_DISCONNECTED` |
| 再送を行う UDP で、確かめる前に相手がいなくなった | 相手から何も届かない時間が `flow_control_request_lifetime` 続いたら、待つのをやめて FIN を送る。`potr_service_close()` は `POTR_ERR_DISCONNECTED` |
| 再送を行う UDP で、確かめ終わる前に期限を過ぎた | 残りを破棄して FIN を送る。`potr_service_close()` は `POTR_ERR_TIMEOUT` |
| 閉塞による FIN が、最後の DATA より先に届いた | 完了目標がないため、DATA を待たずに切断する。後から届いた DATA は、終了したセッションのものとして扱う |
| TCP で、ある経路の FIN を処理した後、ほかの経路に同じセッションのフレームが残っている | すべての経路の接続を終え、残ったフレームを配信も通知もしない。自局が FIN_ACK を待っている間は、すべての経路の接続を残し、FIN_ACK だけを処理する |
| `send_window.next_seq` が wrap して 0 | `FIN_TARGET_VALID` の有無で no-data FIN と区別するため問題なし |

## 対象通信種別

Table: 通信種別別の FIN および FIN_ACK 対応状況

| 通信種別 | FIN 送受信 | FIN_ACK | 備考 |
|---|---|---|---|
| unicast / multicast / broadcast / raw | ○ | × | FIN pending で順序保証。unicast、multicast、broadcast の `potr_service_close()` は、範囲の通知で受け取りを確かめてから FIN を送る。RAW は、末尾の欠落も `reorder_timeout` だけ待ち、届いている DATA と欠落の位置を通知してから切断する |
| unicast_bidir 1:1 | ○ | × | `potr_service_close()` は、範囲の通知か、相手の FIN の番号で受け取りを確かめてから FIN を送る |
| unicast_bidir_n1 | ○ | × | `potr_internal_peer_context` ごとに pending FIN を管理。受け取りの確認も、ピアごとに並行して行う |
| unicast_raw_group (type 11) | ○ | × | 目標通番までの DATA が届いていなければ FIN を相手ごとに保留し、残りの DATA を配信してから切断する。`reorder_timeout` を過ぎた場合は、届いている DATA と欠落の位置を通知し、残りを待たずに FIN として終える。固定の相手は `peer_id` を維持し、範囲の端局は解放して、どちらも `FIN` の記録を残す |
| tcp (type 9) | ○ | ○ | `potr_service_close()` が FIN_ACK を待機 |
| tcp_bidir (type 10) | ○ | ○ | 同上 |

## 実装ファイル

Table: FIN 順序制御の実装ファイルと役割

| ファイル | 役割 |
|---|---|
| `prod/libsrc/porter/api/potr_service_close.c` | TCP close の `FIN` 送信、`FIN_ACK` 待機、タイムアウト処理、戻り値の決定 |
| `prod/libsrc/porter/api/api_close_udp.c` | 再送を行う UDP の、受け取りの確認と、close の戻り値の決定 |
| `prod/libsrc/porter/potr_delivery.c` | 再送を行う UDP の、確かめた番号と未達の記録 |
| `prod/libsrc/porter/thread/potr_block_apply.c` | 閉塞による FIN の送信、未送信のデータの破棄 |
| `prod/libsrc/porter/thread/potr_send_thread.c` | TCP のデータの送信の完了と、確認を待つデータの記録 |
| `prod/libsrc/porter/thread/potr_connect_thread.c` | 接続の終わりの確定と、確かめられなくなったデータの記録、その後の `potr_internal_tcp_conn_drain()` の呼び出し |
| `prod/libsrc/porter/infra/potr_socket_io.c` | 相手が閉じるまで読む接続の設定 (`potr_internal_tcp_conn_set_drain_all()`) と、読んで捨ててから閉じる処理 (`potr_internal_tcp_conn_drain()`) |
| `prod/libsrc/porter/thread/thread_recv_slot.c` | 受け取った DATA を捨てたことの記録 |
| `prod/libsrc/porter/thread/thread_recv_fin.c` | UDP/TCP 共通の pending FIN 判定、切断発火、TCP の `FIN_ACK` 送受信と、FIN を処理した時点の全経路の接続の終了 |
| `prod/libsrc/porter/thread/potr_recv_thread.c` | 受信ループからの FIN 判定と発火の呼び出し、FIN を処理した接続に残ったフレームの破棄、必要なロックの保持 |
| `prod/libsrc/porter/protocol/packet.c` | `potr_internal_packet_build_fin()` / `potr_internal_packet_build_fin_ack()` |
| `prod/libsrc/porter/protocol/config_decode.c` | 設定ファイルの `close_timeout` の読み込み (項目の定義は `config_schema.c`) |
| `prod/include_internal/porter/potr_context.h` | close wait 状態、届いたことを確かめるための記録、`pending_fin` / `fin_target_seq`、FIN を処理した接続の世代 (`tcp_finished_generation[]`)、相手が閉じるまで読む接続の世代 (`tcp_drain_generation[]`) などの保持 |
