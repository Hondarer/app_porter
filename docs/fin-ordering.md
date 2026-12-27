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

そのため、TCP では protocol-level の `FIN` / `FIN_ACK` を用いて「最後に送った DATA が receiver 側で処理され、同期 `POTR_EVENT_DATA` callback が return するまで」を close 完了条件にしています。

## 保証粒度

本仕様が保証するのは次の時点までです。

- receiver 側での `recv_window` からの最終 DATA の pop
- 復号および展開の完了
- 同期 `potr_recv_fn(POTR_EVENT_DATA)` の復帰 (return)

以下は保証対象外です。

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

DATA を 1 件も送信していない場合は no-data FIN とし、`FIN_TARGET_VALID` を付けません。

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

FIN は、接続しているすべての経路へ送ります。1 本以上の経路で送れれば、残りの経路で送れなくても、FIN_ACK を待ちます。相手は、最初に届いた FIN を処理した時点で、残りの経路の接続も閉じるためです。

待機時間は global 設定 `tcp_close_timeout` で制御します。タイムアウト時は強制 close を行い `POTR_ERR_TIMEOUT` を返します。

## 受信側

### FIN をペンディングしてウィンドウ追い付きを待つ

受信側は UDP/TCP 共通で `POTR_FLAG_FIN_TARGET_VALID` の有無により動作を分岐します。

```text
FIN.flags に FIN_TARGET_VALID がない
  → 即 DISCONNECTED

FIN.flags に FIN_TARGET_VALID があり recv_window.next_seq == FIN.ack_num
  → 即 DISCONNECTED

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

TCP では `pending_fin` が解消された時点、または no-data FIN / 追い付き済み FIN を受けた時点で、receiver は `FIN_ACK` を返信してから `POTR_EVENT_DISCONNECTED` を発火します。

```text
receiver:
  FIN target 到達
  → FIN_ACK 送信
  → ほかの経路の接続も終える
  → POTR_EVENT_DISCONNECTED
  → current session をリセット
```

このため sender 側の `potr_service_close()` は、receiver 側 callback 完了後に close 成功へ進みます。

受信側サービス自体は auto-close しません。TCP セッションだけを閉じ、listen / accept は継続します。

### TCP: FIN の後に、ほかの経路に残ったフレーム

TCP では、同じ DATA と FIN をすべての経路へ送ります。ある経路で FIN を処理した時点で、ほかの経路には、同じセッションの PING、DATA、FIN が未処理のまま残っている場合があります。  
これらを処理すると、切断の後に、同じセッションの接続、DATA、切断をもう一度通知することになります。そのため、FIN を処理した経路の受信を終え、ほかの経路の接続を次のとおり扱います。

Table: FIN を処理した時点の状態と、ほかの経路の接続の扱い

| 自局の状態 | ほかの経路の接続 | 残ったフレームの扱い |
|---|---|---|
| `potr_service_close()` が FIN_ACK を待っていない | すぐに閉じる | 処理しない |
| `potr_service_close()` が FIN_ACK を待っている (両端が同時に閉じた) | `potr_service_close()` が待機を終えるまで残す | FIN_ACK だけを処理し、残りを破棄する。通信記録の結果は `SESSION` |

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
DATA[seq=N] ----------------> pop -> callback(DATA) return
FIN[target_valid, ack_num=N+1] -> pending または即時解消
                                 target 到達
                                 -> FIN_ACK[ack_num=N+1]
FIN_ACK 受信
→ potr_service_close() 成功
→ socket teardown
```

### no-data FIN

```text
FIN.flags = FIN
FIN_TARGET_VALID なし
→ receiver は即 DISCONNECTED
→ TCP では続けて FIN_ACK を返信
```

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
| TCP close wait 中に FIN_ACK 未着 | `tcp_close_timeout` 超過で強制 close、`potr_service_close()` は `POTR_ERR_TIMEOUT` |
| TCP で送信を続けられない異常が起き、送信できなかったデータがある | 残ったデータを送らずに破棄し、`potr_service_close()` は `POTR_ERR_DISCONNECTED` |
| 閉塞による FIN が、最後の DATA より先に届いた | 完了目標がないため、DATA を待たずに切断する。後から届いた DATA は、終了したセッションのものとして扱う |
| TCP で、ある経路の FIN を処理した後、ほかの経路に同じセッションのフレームが残っている | すべての経路の接続を終え、残ったフレームを配信も通知もしない。自局が FIN_ACK を待っている間は、FIN_ACK だけを処理する |
| `send_window.next_seq` が wrap して 0 | `FIN_TARGET_VALID` の有無で no-data FIN と区別するため問題なし |

## 対象通信種別

Table: 通信種別別の FIN および FIN_ACK 対応状況

| 通信種別 | FIN 送受信 | FIN_ACK | 備考 |
|---|---|---|---|
| unicast / multicast / broadcast / raw | ○ | × | FIN pending で順序保証。RAW は、末尾の欠落も `reorder_timeout` だけ待ち、届いている DATA と欠落の位置を通知してから切断する |
| unicast_bidir 1:1 | ○ | × | UDP 系として動作 |
| unicast_bidir_n1 | ○ | × | `potr_internal_peer_context` ごとに pending FIN を管理 |
| unicast_raw_group (type 11) | ○ | × | 目標通番までの DATA が届いていなければ FIN を相手ごとに保留し、残りの DATA を配信してから切断する。`reorder_timeout` を過ぎた場合は、届いている DATA と欠落の位置を通知し、残りを待たずに FIN として終える。固定の相手は `peer_id` を維持し、範囲の端局は解放して、どちらも `FIN` の記録を残す |
| tcp (type 9) | ○ | ○ | `potr_service_close()` が FIN_ACK を待機 |
| tcp_bidir (type 10) | ○ | ○ | 同上 |

## 実装ファイル

Table: FIN 順序制御の実装ファイルと役割

| ファイル | 役割 |
|---|---|
| `prod/libsrc/porter/api/potr_service_close.c` | TCP close の `FIN` 送信、`FIN_ACK` 待機、タイムアウト処理 |
| `prod/libsrc/porter/thread/potr_block_apply.c` | 閉塞による FIN の送信、未送信のデータの破棄 |
| `prod/libsrc/porter/thread/thread_recv_fin.c` | UDP/TCP 共通の pending FIN 判定、切断発火、TCP の `FIN_ACK` 送受信と、FIN を処理した時点の全経路の接続の終了 |
| `prod/libsrc/porter/thread/potr_recv_thread.c` | 受信ループからの FIN 判定と発火の呼び出し、FIN を処理した接続に残ったフレームの破棄、必要なロックの保持 |
| `prod/libsrc/porter/protocol/packet.c` | `potr_internal_packet_build_fin()` / `potr_internal_packet_build_fin_ack()` |
| `prod/libsrc/porter/protocol/config_decode.c` | 設定ファイルの `tcp_close_timeout` の読み込み (項目の定義は `config_schema.c`) |
| `prod/include_internal/porter/potr_context.h` | close wait 状態、`pending_fin` / `fin_target_seq`、FIN を処理した接続の世代 (`tcp_finished_generation[]`) などの保持 |
