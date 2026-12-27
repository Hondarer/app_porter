# UDP のデータ転送と再送のシーケンス

[通信シーケンスの一覧](sequence.md) へ戻ります。

## 正常送受信 (非ブロッキング)

`POTR_SEND_BLOCKING` を指定せずに `potr_service_send()` を呼び出したときのデータフローです。片方向 type 1-6 では初回の有効 `DATA` 受信でも CONNECTED が成立します。

```mermaid
sequenceDiagram
    autonumber
    participant SAPP as アプリ<br>(送信側)
    participant Q as 送信キュー
    participant ST as 送信スレッド
    participant UDP as UDP
    participant RRT as 受信スレッド<br>(受信者)
    participant RAPP as アプリ<br>(受信側)
    participant NQ as 通知キュー
    participant NT as 通知専用スレッド

    SAPP->>Q: potr_service_send(handle, POTR_PEER_NA, data, size, 0, NULL)<br>→ エレメントを push して即座に復帰
    Q-->>SAPP: POTR_OK

    Note over Q, ST: 非同期に処理

    Q->>ST: pop (エレメント取り出し)
    ST->>ST: seq_num 付与<br>送信ウィンドウへ登録<br>パケット構築
    ST->>UDP: sendto (選択中グループのパス)

    UDP->>RRT: recvfrom → DATA パケット受信
    RRT->>RRT: service_id 照合<br>セッション識別<br>受信ウィンドウへ格納

    alt 初回受信 (片方向 type 1-6 かつ health_alive = 0)
        RRT->>NQ: 通知内容を保持して登録
        NQ->>NT: 登録順に取り出す
        NT->>RAPP: callback(service_id, POTR_PEER_NA, POTR_EVENT_CONNECTED, NULL, 0)
    end

    RRT->>NQ: 通知内容を保持して登録
    NQ->>NT: 登録順に取り出す
    NT->>RAPP: callback(service_id, POTR_PEER_NA, POTR_EVENT_DATA, data, size)
```

Figure: 正常送受信 (非ブロッキング)

## 正常送受信 (ブロッキング)

`POTR_SEND_BLOCKING` を指定して `potr_service_send()` を呼び出したときのデータフローです。  
送信完了まで `potr_service_send()` は復帰しません。

```mermaid
sequenceDiagram
    autonumber
    participant SAPP as アプリ<br>(送信側)
    participant Q as 送信キュー
    participant ST as 送信スレッド
    participant UDP as UDP

    SAPP->>+Q: potr_service_send(handle, POTR_PEER_NA, data, size, POTR_SEND_BLOCKING, NULL)

    Q->>Q: (1) 登録用ロックを取得し、全エレメントを push<br>最後のエレメントの番号 (チケット) を保持
    Note over Q: 1 メッセージの断片を連続して格納する

    Q->>ST: pop → パケット構築 → sendto
    ST->>UDP: sendto (選択中グループのパス)
    ST->>Q: complete() (completed_seq をインクリメント)

    Q->>Q: (2) completed_seq >= チケット になるまで待機
    Note over Q: 送信スレッドは登録順に完了させるため<br>先行の送信も送信済みになる

    Q-->>-SAPP: POTR_OK

    Note over SAPP: 返却時点で UDP 送信済み
```

Figure: 正常送受信 (ブロッキング)

## フラグメント化と結合

送信データが 1 パケットに収まらない場合の分割・結合処理です。

```mermaid
sequenceDiagram
    autonumber
    participant SAPP as アプリ<br>(送信側)
    participant Q as 送信キュー
    participant ST as 送信スレッド
    participant UDP as UDP
    participant RRT as 受信スレッド<br>(受信者)
    participant RAPP as アプリ<br>(受信側)
    participant NQ as 通知キュー
    participant NT as 通知専用スレッド

    SAPP->>Q: potr_service_send(handle, POTR_PEER_NA, data, size=max_payload×3, 0, NULL)<br>1 パケットに収まらないためフラグメント化

    Q->>Q: フラグ MORE_FRAG のエレメント push (1/3)
    Q->>Q: フラグ MORE_FRAG, CONTINUATION のエレメント push (2/3)
    Q->>Q: フラグ CONTINUATION (最終) のエレメント push (3/3)

    ST->>UDP: DATA[seq=10, MORE_FRAG] (フラグメント 1)
    ST->>UDP: DATA[seq=11, MORE_FRAG, CONTINUATION] (フラグメント 2)
    ST->>UDP: DATA[seq=12, CONTINUATION] (フラグメント 3、最終)

    UDP->>RRT: DATA[seq=10, MORE_FRAG] 受信
    RRT->>RRT: frag_buf に蓄積<br>(MORE_FRAG: 続きを待つ)

    UDP->>RRT: DATA[seq=11, MORE_FRAG, CONTINUATION] 受信
    RRT->>RRT: frag_buf に追加

    UDP->>RRT: DATA[seq=12, CONTINUATION] 受信
    RRT->>RRT: frag_buf に追加<br>フラグメント結合完了

    RRT->>NQ: 通知内容を保持して登録
    NQ->>NT: 登録順に取り出す
    NT->>RAPP: callback(service_id, POTR_PEER_NA, POTR_EVENT_DATA, 結合済みデータ, 全体 size)
```

Figure: フラグメント化と結合 (3 フラグメントの例)

相手が 1 パケットで受け取れる大きさが自局の上限より小さい場合は、送信スレッドが、送信キューのエレメントを送る直前にさらに分けます。

```mermaid
sequenceDiagram
    autonumber
    participant Q as 送信キュー
    participant ST as 送信スレッド
    participant UDP as UDP
    participant RRT as 受信スレッド<br>(相手)

    RRT->>UDP: PING[max_receive_payload=1276]
    UDP->>ST: 相手の値 1,276 を取り込む<br>(受信スレッドが記録)

    Q->>ST: エレメント 1 (1,370 バイト、MORE_FRAG)
    ST->>UDP: DATA[seq=10] 1,270 バイト (MORE_FRAG)
    Q->>ST: エレメント 2 (1,370 バイト、MORE_FRAG, CONTINUATION)
    ST->>UDP: DATA[seq=11] エレメント 1 の余り 100 バイト<br>+ エレメント 2 の先頭 1,164 バイト
    Q->>ST: エレメント 3 (最終、CONTINUATION)
    ST->>UDP: DATA[seq=12] エレメント 2 の余り 206 バイト<br>+ エレメント 3
    UDP->>RRT: DATA[seq=10〜12] 受信
    RRT->>RRT: 届いた順に結合
```

Figure: 相手に合わせて送る直前に分ける例 (自局の上限 1,376 バイト、相手の値 1,276 バイト、暗号化なし)

先頭のフラグメントを受け取っていない状態で受け取った `CONTINUATION` のあるフラグメントは、破棄します。  
途中から受信を始めた場合や、欠番と REJECT の後に、残った末尾だけを通知しないためです。詳細は [プロトコル](protocol.md#フラグメント化と結合) を参照してください。

## NACK による再送

パケット ロスが発生した場合の再送シーケンスです。

```mermaid
sequenceDiagram
    autonumber
    participant ST as 送信スレッド
    participant SRT as 受信スレッド<br>(送信側)
    participant SUDP as UDP<br>(送信側)
    participant RUDP as UDP<br>(受信側)
    participant RRT as 受信スレッド<br>(受信側)

    ST->>SUDP: DATA[seq=10] 送信
    ST->>SUDP: DATA[seq=11] 送信
    ST->>SUDP: DATA[seq=12] 送信

    SUDP->>RUDP: DATA[seq=10] 到着
    SUDP--xRUDP: DATA[seq=11] ロスト
    SUDP->>RUDP: DATA[seq=12] 到着

    RUDP->>RRT: DATA[seq=10] 受信 → 処理 OK
    RUDP->>RRT: DATA[seq=12] 受信

    RRT->>RRT: seq=11 の欠番を検出

    alt reorder_timeout = 0 (即時・既定値)
        RRT->>SUDP: NACK[ack_num=11、受け入れた最大の送出番号] 送信<br>(全パスから送信者へユニキャスト)
    else reorder_timeout > 0 (リオーダー待機)
        RRT->>RRT: タイマー開始<br>(deadline = now + reorder_timeout)<br>→ 待機中に seq=11 が到着すれば NACK 不要
        Note over RRT, SUDP: タイムアウト後に check_reorder_timeout が NACK を送出<br>(以下は NACK 送出後と同じフロー)
        RRT->>SUDP: NACK[ack_num=11、受け入れた最大の送出番号] 送信 (タイムアウト後)
    end

    SUDP->>SRT: NACK[ack_num=11] 受信
    SRT->>SRT: 送信ウィンドウから seq=11 を検索し、<br>再送を待つ印を付ける
    SRT->>ST: 再送を渡す (待たずに受信へ戻る)

    ST->>SUDP: DATA[seq=11] 再送 (選択中グループのパス)<br>新しい DATA より先に送る
    ST->>ST: 再送の送出番号、経路の数、時刻を記録

    SUDP->>RUDP: DATA[seq=11] 到着

    RUDP->>RRT: DATA[seq=11] 受信<br>受信ウィンドウから seq=11 取り出し
    RRT->>RRT: seq=11, 12 の順で整列
```

Figure: NACK による再送

再送した DATA も失われた場合のシーケンスです。1 経路で、送出番号 100 で再送した例です。

```mermaid
sequenceDiagram
    autonumber
    participant ST as 送信スレッド
    participant SRT as 受信スレッド<br>(送信側)
    participant RRT as 受信スレッド<br>(受信側)

    ST--xRRT: DATA[seq=11] 再送 (送出番号 100) → ロスト
    ST->>RRT: DATA[seq=20] 送信 (送出番号 101)
    ST->>RRT: DATA[seq=21] 送信 (送出番号 102)

    RRT->>SRT: NACK[ack_num=11、送出番号 102]
    SRT->>SRT: 102 は 100 + 3 × 1 より小さい<br>→ 重複として無視する

    ST->>RRT: DATA[seq=22] 送信 (送出番号 103)
    RRT->>SRT: NACK[ack_num=11、送出番号 103]
    SRT->>SRT: 103 は 100 + 3 × 1 以上<br>→ 再送が失われたと判定する
    SRT->>ST: 再送を渡す (200 ミリ秒を待たない)
    ST->>RRT: DATA[seq=11] 再送 (送出番号 104)
```

Figure: 失われた再送を送出番号で見分ける

再送が届かないまま期限を過ぎると、受信側は切断します。期限と NACK を送り直す間隔は [再送を待つ期限](protocol.md#再送を待つ期限) を参照してください。

再送の後に続くパケットがない場合は、送出番号が進まないため、再送から 200 ミリ秒を過ぎた後の NACK で再送します。判定の条件は [NACK 重複抑制](protocol.md#nack-重複抑制) を参照してください。

## 送信の速さの制限による待ち

`send_rate_limit` を設定したサービスで、送れる量 (残量) が足りない場合のシーケンスです。待つ間に再送が渡された例です。

```mermaid
sequenceDiagram
    autonumber
    participant Q as 送信キュー
    participant ST as 送信スレッド
    participant LIM as 残量
    participant RT as 受信スレッド<br>(送信側)
    participant HT as ヘルス チェック<br>スレッド
    participant UDP as UDP

    Q->>ST: pop
    ST->>LIM: 後続を詰めた長さ × 経路の数を送れるか確かめる
    LIM-->>ST: 不足 (たまるまでの時間)
    Note over ST: ロックを保持せずに待つ

    HT->>UDP: PING (待たずに送る)
    HT->>LIM: 渡せた長さを差し引く (負になることがある)

    RT->>ST: NACK の再送を渡して起こす
    ST->>LIM: 再送を送れるか確かめ、足りなければ待つ
    ST->>UDP: DATA 再送 (新しい DATA より先)
    ST->>LIM: 渡せた長さを差し引く

    ST->>LIM: 新しい DATA を送れるか確かめ、足りなければ待つ
    ST->>ST: 残量に収まる分を組み立て、送信ウィンドウに登録し、封緘
    ST->>UDP: DATA
    ST->>LIM: 渡せた長さを差し引く
```

Figure: 送信の速さの制限による待ち

## リオーダー バッファー (reorder_timeout > 0) {#reorder-buffer}

`reorder_timeout` の実効値が 0 でない場合は、欠番検出後にただちに NACK や DISCONNECTED を発行せず、その時間だけ待機します。待機中に欠落パケットが到着した場合は NACK/DISCONNECTED を発行せずに正常配信します。  
省略した場合の実効値は、RAW モードが 10 ミリ秒、ほかの通信種別が 0 です。

### 通常モード: 待機中に到着した場合 (NACK なし)

```mermaid
sequenceDiagram
    autonumber
    participant ST as 送信スレッド
    participant SUDP as UDP<br>(送信側)
    participant RUDP as UDP<br>(受信側)
    participant RRT as 受信スレッド
    participant RAPP as アプリ<br>(受信側)
    participant NQ as 通知キュー
    participant NT as 通知専用スレッド

    ST->>SUDP: DATA[seq=10] 送信
    ST->>SUDP: DATA[seq=11] 送信 (遅延)
    ST->>SUDP: DATA[seq=12] 送信

    SUDP->>RUDP: DATA[seq=10] 到着
    RUDP->>RRT: DATA[seq=10] 受信 → 処理 OK
    RRT->>NQ: 通知内容を保持して登録
    NQ->>NT: 登録順に取り出す
    NT->>RAPP: callback(service_id, POTR_PEER_NA, POTR_EVENT_DATA, data[10], size)

    SUDP->>RUDP: DATA[seq=12] 到着 (seq=11 より先に到達)

    RUDP->>RRT: DATA[seq=12] 受信
    RRT->>RRT: seq=11 の欠番を検出<br>タイマー開始 (reorder_timeout)
    Note over RRT: deadline 内は NACK を保留

    SUDP->>RUDP: DATA[seq=11] 到着 (追い越し解消)
    RUDP->>RRT: DATA[seq=11] 受信<br>欠番が埋まった → 待機を解除
    RRT->>RRT: seq=11, 12 の順で取り出し
    RRT->>NQ: 通知内容を保持して登録
    NQ->>NT: 登録順に取り出す
    NT->>RAPP: callback(service_id, POTR_PEER_NA, POTR_EVENT_DATA, data[11], size)
    RRT->>NQ: 通知内容を保持して登録
    NQ->>NT: 登録順に取り出す
    NT->>RAPP: callback(service_id, POTR_PEER_NA, POTR_EVENT_DATA, data[12], size)

    Note over RRT: NACK は送出されなかった
```

Figure: リオーダー - 通常モード: 待機中に到着した場合 (NACK なし)

### RAW モード: 待機中に到着した場合 (DISCONNECTED なし)

```mermaid
sequenceDiagram
    autonumber
    participant ST as 送信スレッド
    participant SUDP as UDP<br>(送信側)
    participant RUDP as UDP<br>(受信側)
    participant RRT as 受信スレッド
    participant RAPP as アプリ<br>(受信側)
    participant NQ as 通知キュー
    participant NT as 通知専用スレッド

    ST->>SUDP: DATA[seq=10] 送信
    ST->>SUDP: DATA[seq=11] 送信 (遅延)
    ST->>SUDP: DATA[seq=12] 送信

    SUDP->>RUDP: DATA[seq=10] 到着
    RUDP->>RRT: DATA[seq=10] 受信 → 処理 OK
    RRT->>NQ: 通知内容を保持して登録
    NQ->>NT: 登録順に取り出す
    NT->>RAPP: callback(service_id, POTR_PEER_NA, POTR_EVENT_DATA, data[10], size)

    SUDP->>RUDP: DATA[seq=12] 到着 (seq=11 より先に到達)

    RUDP->>RRT: DATA[seq=12] 受信
    RRT->>RRT: seq=11 の欠番を検出 (RAW)<br>タイマー開始 (reorder_timeout)
    Note over RRT: 期限までは seq=12 を保持して待つ

    SUDP->>RUDP: DATA[seq=11] 到着 (追い越し解消)
    RUDP->>RRT: DATA[seq=11] 受信<br>欠番が埋まった → 待機を解除
    RRT->>RRT: seq=11, 12 の順で取り出し
    RRT->>NQ: 通知内容を保持して登録
    NQ->>NT: 登録順に取り出す
    NT->>RAPP: callback(service_id, POTR_PEER_NA, POTR_EVENT_DATA, data[11], size)
    RRT->>NQ: 通知内容を保持して登録
    NQ->>NT: 登録順に取り出す
    NT->>RAPP: callback(service_id, POTR_PEER_NA, POTR_EVENT_DATA, data[12], size)

    Note over RRT: DISCONNECTED は発火しなかった
```

Figure: リオーダー - RAW モード: 待機中に届いた場合 (DISCONNECTED なし)

## REJECT による切断と復帰

送信ウィンドウから evict 済みのパケットを要求した場合のシーケンスです。

```mermaid
sequenceDiagram
    autonumber
    participant ST as 送信スレッド
    participant UDP as UDP
    participant RRT as 受信スレッド
    participant RAPP as アプリ<br>(受信側)
    participant NQ as 通知キュー
    participant NT as 通知専用スレッド

    ST->>UDP: DATA[seq=0..15] 送信 (ウィンドウサイズ 16)

    Note over ST: ウィンドウが満杯→ seq=0 を evict

    ST->>UDP: DATA[seq=16] 送信 (seq=0 が evict される)

    UDP--xRRT: DATA[seq=0] ロスト

    RRT->>RRT: seq=0 の欠番を検出
    RRT->>UDP: NACK[ack_num=0] 送信

    UDP->>ST: NACK[ack_num=0] 受信
    ST->>ST: 送信ウィンドウから seq=0 を検索<br>→ evict 済みで見つからない

    ST->>UDP: REJECT[ack_num=0] 送信

    UDP->>RRT: REJECT[ack_num=0] 受信
    RRT->>RRT: ack_num=0 が自スロットの欠番か判定

    RRT->>NQ: 通知内容を保持して登録
    NQ->>NT: 登録順に取り出す
    NT->>RAPP: callback(service_id, POTR_PEER_NA, POTR_EVENT_DISCONNECTED, NULL, 0)
    RRT->>RRT: 受信の状態を破棄<br>(受信ウィンドウ、フラグメント、リオーダー、セッション既知状態)

    Note over RRT: 次に届いたパケットで受信ウィンドウを初期化して復帰

    UDP->>RRT: DATA[seq=17] 受信
    RRT->>RRT: 新セッションとして採用し<br>seq=17 で受信ウィンドウを初期化
    RRT->>NQ: 通知内容を保持して登録
    NQ->>NT: 登録順に取り出す
    NT->>RAPP: callback(service_id, POTR_PEER_NA, POTR_EVENT_CONNECTED, NULL, 0)
    RRT->>NQ: 通知内容を保持して登録
    NQ->>NT: 登録順に取り出す
    NT->>RAPP: callback(service_id, POTR_PEER_NA, POTR_EVENT_DATA, ...)
```

Figure: REJECT による切断と復帰

送信者は、要求された DATA が、受信者の受け取れる大きさを超える場合も、同じ手順で REJECT を返します。受信者の値を知る前に送った DATA が、大きすぎて届かなかった場合です。  
送信者は NACK から受信者の値を知るため、復帰した後の DATA は、受信者が受け取れる大きさで届きます。

## RAW モード: 届かない通番を飛ばす (DATA)

DATA パケットの通番が飛び、待っても欠番が届かない場合のシーケンスです。

```mermaid
sequenceDiagram
    autonumber
    participant ST as 送信スレッド
    participant SUDP as UDP<br>(送信側)
    participant RUDP as UDP<br>(受信側)
    participant RRT as 受信スレッド
    participant RAPP as アプリ<br>(受信側)
    participant NQ as 通知キュー
    participant NT as 通知専用スレッド

    ST->>SUDP: DATA[seq=10] 送信
    ST->>SUDP: DATA[seq=11] 送信 (ロスト)
    ST->>SUDP: DATA[seq=12] 送信

    SUDP->>RUDP: DATA[seq=10] 到着
    SUDP--xRUDP: DATA[seq=11] ロスト
    SUDP->>RUDP: DATA[seq=12] 到着

    RUDP->>RRT: DATA[seq=10] 受信 → 処理 OK
    RUDP->>RRT: DATA[seq=12] 受信

    RRT->>RRT: seq=11 の欠番を検出<br>(RAW: NACK は送信しない)<br>seq=12 を保持し、タイマー開始<br>(省略時は 10 ms。0 の場合は待たない)

    Note over RRT: 期限まで待っても seq=11 が届かない

    RRT->>RRT: 基点を seq=12 へ進める<br>(セッションは変えない)
    RRT->>NQ: 通知内容を保持して登録
    NQ->>NT: 登録順に取り出す
    NT->>RAPP: callback(service_id, POTR_PEER_NA, POTR_EVENT_DISCONNECTED, NULL, 0)
    RRT->>NQ: 通知内容を保持して登録
    NQ->>NT: 登録順に取り出す
    NT->>RAPP: callback(service_id, POTR_PEER_NA, POTR_EVENT_CONNECTED, NULL, 0)
    RRT->>NQ: 通知内容を保持して登録
    NQ->>NT: 登録順に取り出す
    NT->>RAPP: callback(service_id, POTR_PEER_NA, POTR_EVENT_DATA, data[seq=12], size)

    Note over RRT: 遅れて届いた seq=11 は捨てる
```

Figure: RAW モード - 届かない通番を飛ばす (DATA)

失うのは、届かなかった seq=11 のデータだけです。  
続く通番にも欠番がある場合は、そこから改めて待ち、欠落ごとに切断と接続を通知します。

## RAW モード: 末尾の欠落を通知する (PING)

後続の DATA がなく、PING の `seq_num` から欠落が分かる場合のシーケンスです。

```mermaid
sequenceDiagram
    autonumber
    participant HT as ヘルス チェック<br>スレッド (送信者)
    participant UDP as UDP
    participant RRT as 受信スレッド
    participant RAPP as アプリ<br>(受信側)
    participant NQ as 通知キュー
    participant NT as 通知専用スレッド

    Note over RRT: recv_window.next_seq = 10

    HT->>UDP: DATA[seq=10..12] 送信 (ロスト)
    UDP--xRRT: DATA[seq=10..12] ロスト

    HT->>UDP: PING[seq=13]<br>(next_seq=13 を通知)
    UDP->>RRT: PING[seq=13] 受信

    RRT->>RRT: PING の seq_num(13) が next_seq(10) より先<br>→ seq=10〜12 の欠番を検出し、タイマー開始<br>(省略時は 10 ms。0 の場合は待たない)

    Note over RRT: 期限まで待っても seq=10〜12 が届かない

    RRT->>RRT: 基点を seq=13 へ進める<br>(セッションは変えない)
    RRT->>NQ: 通知内容を保持して登録
    NQ->>NT: 登録順に取り出す
    NT->>RAPP: callback(service_id, POTR_PEER_NA, POTR_EVENT_DISCONNECTED, NULL, 0)
    RRT->>NQ: 通知内容を保持して登録
    NQ->>NT: 登録順に取り出す
    NT->>RAPP: callback(service_id, POTR_PEER_NA, POTR_EVENT_CONNECTED, NULL, 0)

    Note over RRT: 続けて欠けた seq=10〜12 は<br>1 か所の欠落として 1 回だけ通知する
```

Figure: RAW モード - 末尾の欠落を通知する (PING)

## フロー制御による抑制と解除

受信側の構成で `flow_control_capacity` を指定した場合の動作です。  
受信者は、すべてのフロー制御パケットに送出上限 (次に受信する通番 + 許可数) を載せ、送信者は送出上限に達したら自分で止まります。OS の受信バッファーに基づく送出上限を使う受信側では、許可数は、占有量による許可数と受信バッファーの幅の小さいほうです。  
`multicast` と `broadcast` の送信者は、除外していない受信者のうち 1 台でも「止める状態」(要求中、または送出上限に達している) であれば、新しい DATA の送出を止めます。  
止めていた時間の積算が猶予時間 (`flow_control_grace`) に達した受信者を、送信者は除外します。  
送出上限の最初の通知と更新を送るのは、監視対象の受信者だけです (後述の「multicast の監視対象の選択と入れ替わり」)。

```mermaid
sequenceDiagram
    participant SApp as 送信側の利用側
    participant S as 送信者
    participant R as 受信者
    participant RApp as 受信側の利用側

    Note over S: 最初の通知までは、初期の幅 (4 パケット) を超えて送出しない<br>(multicast と broadcast の送信者を除く)
    Note over R: 送信者を新しい通信として採用した
    R->>S: FLOW_CONTROL (状態 = 解除、最初の送出上限)
    Note over S: 送出上限を保持する
    SApp->>S: potr_service_send()
    S->>R: DATA
    Note over R: 前回知らせた範囲の半分以上を受信し<br>占有量が解除のしきい値を下回っている
    R->>S: FLOW_CONTROL (状態 = 解除、送出上限の更新)
    Note over S: 送出上限を上書きする
    S->>R: DATA
    Note over R: 通知キューの占有量が<br>要求のしきい値 (既定 80%) を超えた
    R->>S: FLOW_CONTROL (状態 = 抑制の要求、送出上限)
    Note over S: 新しい DATA の送出を止める<br>再送、PING、FIN は継続する
    SApp->>S: potr_service_send()
    Note over S: 送信キューに空きがあれば受け付ける<br>空きがなければ POTR_ERR_FULL<br>(POTR_SEND_BLOCKING ありは空きを待つ)
    R->>RApp: POTR_EVENT_DATA (コールバック)
    loop 再送周期 (既定 200 ms) ごと
        R->>S: FLOW_CONTROL (状態 = 抑制の要求)
        Note over S: 要求の期限を<br>受信時刻 + 有効期限 (既定 1,000 ms) へ更新
    end
    Note over R: コールバックからの復帰で占有量が<br>解除のしきい値 (既定 50%) を下回った
    R->>S: FLOW_CONTROL (状態 = 解除、新しい送出上限)
    Note over S: 送出上限まで送出を再開する
    S->>R: DATA
```

Figure: フロー制御による抑制と解除のシーケンス

解除が失われた場合と、抑制を要求した受信者が停止した場合は、要求の期限が過ぎた時点で送信者が送出を再開します。

送信者が送出上限まで送り終えたときの動作は、次のとおりです。

```mermaid
sequenceDiagram
    participant S as 送信者
    participant R as 受信者

    S->>R: DATA (送出上限の直前の通番まで)
    Note over S: 次に割り当てる通番が送出上限に達した<br>新しい DATA の送出を止める
    alt 占有量が解除のしきい値を下回っている
        R->>S: FLOW_CONTROL (状態 = 解除、送出上限の更新)
        Note over S: 新しい送出上限まで送出を再開する
    else 占有量が解除のしきい値以上である
        R->>S: FLOW_CONTROL (状態 = 抑制の要求、送出上限)
        Note over R: 要求中へ遷移し、再送周期ごとに再送する
    end
    opt 送出上限で止まったまま、更新が届かない
        Note over S: 止まり始めてから 10 ms 後に問い合わせる<br>以後は間隔を 2 倍にし、再送周期を上限とする
        S->>R: FLOW_CONTROL (状態 = 問い合わせ)
        alt 受信側が応答する
            R->>S: FLOW_CONTROL (その時点の状態、送出上限)
            Note over S: 応答の送出上限で送出を再開する
        else 有効期限の間、相手から何も届かない
            Note over S: 止まった時点から有効期限 (既定 1,000 ms) が経過したら<br>相手がいないものとして送出上限を破棄する
            Note over S: その後にパケットが届いた時点で<br>その通番から初期の幅 (4 パケット) までに抑え<br>問い合わせを送出する
        end
    end
```

Figure: 送出上限まで送り終えたときのシーケンス

UDP の送信側は、送出する DATA があるのに送出上限または初期の幅で止まっている間、問い合わせを送出します。  
最初の問い合わせは、止まり始めてから 10 ms 後です。以後は間隔を 2 倍にし、`flow_control_request_interval` を上限とします。  
`multicast` と `broadcast` の送信者は、問い合わせの代わりに、同じ間隔で監視対象の一覧を送出し直します。  
上限ありの状態では、相手から何らかのパケット (フロー制御パケット、受信報告、NACK、PING、DATA) が届いている間、送出上限を破棄しません。  
何も届かないまま有効期限 (`flow_control_request_lifetime`、既定 1,000 ms) が経過した場合は、相手がいないものとして送出上限を破棄します。  
その後にパケットが届いた時点で、`multicast` と `broadcast` 以外の送信側は、その通番から初期の幅 (4 パケット) までに抑え、問い合わせを送出します。  
`multicast` と `broadcast` の送信者は、初期の幅を適用せず、破棄の後は、フロー制御パケットまたは送出上限を載せた受信報告を受けた時点で、再び送出上限を保持します。  
最初の通知を受けていない状態では、相手からパケットが届いていても、有効期限の後に相手がいないものとして扱います。  
そのあと届いたパケットからは、`multicast` と `broadcast` 以外は初期の幅と問い合わせに戻ります。  
`multicast` と `broadcast` は、フロー制御パケットまたは送出上限を載せた受信報告を受けた時点で、送出上限を再び保持します。

## 容量を設定していない受信側の送出上限の更新

受信側の構成で `flow_control_capacity` を指定していない場合も、`unicast`、`multicast`、`broadcast`、`unicast_bidir`、`unicast_bidir_n1` の受信側は、OS の受信バッファーに収まると見積もった DATA パケットの数 (受信バッファーの幅) を許可数として、送出上限を知らせます。  
受信側は抑制の要求を送らず、送出上限の最初の通知と更新だけを送ります。  
次の図は、OS へ 4 MiB の受信バッファーを要求したあと、Linux の `net.core.rmem_max` が既定 (212,992) のままの受信者の例です。  
Linux は設定値を 2 倍にして保持するため、取得する大きさは 425,984 byte で、受信バッファーの幅は 84 パケットです。

```mermaid
sequenceDiagram
    participant S as 送信者
    participant R as 受信者

    Note over R: サービスを開くときに<br>OS へ 4 MiB を要求し、SO_RCVBUF を取得する<br>受信バッファーの幅 (84) を求める
    S->>R: PING
    Note over R: 送信者を新しい通信として採用した
    R->>S: FLOW_CONTROL (状態 = 解除、送出上限 = 次に受信する通番 + 84)
    loop 連続した送信
        S->>R: DATA
        Note over R: 前回知らせた範囲の半分 (42 パケット) を受信した
        R->>S: FLOW_CONTROL (状態 = 解除、送出上限の更新)
    end
    Note over S: 送出上限に達した場合は止まり<br>次の更新で送出を再開する
    opt 相手が送出上限まで送り終えた
        R->>S: FLOW_CONTROL (状態 = 解除、送出上限の更新)
    end
```

Figure: 容量を設定していない受信側が送出上限を更新するシーケンス

OS の受信バッファーの大きさを取得できなかった受信側と、`flow_control_receive_buffer_percent` に `-1` を指定した受信側は、容量を指定していなければ送出上限を使いません。  
最初に送出できる時点で「上限なし」を 1 回送り、問い合わせを受けた場合も「上限なし」を返します。  
送信側は、「上限なし」を受けてから相手のセッションが変わるまで、その相手に送出上限がないものとして扱います。

## multicast の監視対象の選択と入れ替わり

`multicast` と `broadcast` では、送出上限を知らせるのは、送信者が選んだ監視対象の受信者だけです。  
受信者は受信報告に、許可数の上限 (`seq_num`) と送出上限 (`ack_num`) を載せます。  
送信者は、受信者ごとの余裕 (送出上限 − 次に割り当てる通番) が小さいほうから監視対象を選びます。  
次の図は、監視する数の下限 (`flow_control_monitored_receiver_count`) が 1 で、監視する数が 1 の例です。

```mermaid
sequenceDiagram
    participant S as 送信者
    participant R1 as 受信者 1
    participant R2 as 受信者 2

    R1->>S: REPORT (seq_num = 許可数の上限、ack_num = 送出上限)
    R2->>S: REPORT (seq_num = 許可数の上限、ack_num = 送出上限)
    Note over S: 余裕を記録し、余裕が小さい受信者 1 を監視対象に選ぶ
    S->>R1: FLOW_CONTROL (状態 = 監視対象の一覧、受信者 1)
    S->>R2: FLOW_CONTROL (状態 = 監視対象の一覧、受信者 1)
    Note over R1: 一覧に自身が含まれる<br>その時点の送出上限を 1 回返す
    R1->>S: FLOW_CONTROL (状態 = 解除、送出上限)
    Note over R2: 一覧に自身が含まれない<br>送出上限を送出しない
    loop flow_control_request_interval (既定 200 ms) ごと
        S->>R1: FLOW_CONTROL (状態 = 監視対象の一覧)
        S->>R2: FLOW_CONTROL (状態 = 監視対象の一覧)
        R1->>S: FLOW_CONTROL (状態 = 解除、送出上限)
    end
    Note over R2: 受信の処理が遅くなった
    R2->>S: REPORT (seq_num = 許可数の上限、ack_num = 小さい送出上限)
    Note over S: 受信者 2 の余裕が最も小さくなった<br>受信者 2 を監視対象に選び直し<br>受信者 1 の送出上限を破棄する
    S->>R1: FLOW_CONTROL (状態 = 監視対象の一覧、受信者 2)
    S->>R2: FLOW_CONTROL (状態 = 監視対象の一覧、受信者 2)
    Note over R1: 監視対象でなくなった<br>送出上限を知らせていない状態に戻す
    Note over R2: 一覧に自身が含まれる<br>その時点の送出上限を 1 回返す
    R2->>S: FLOW_CONTROL (状態 = 解除、送出上限)
    Note over S: 受信者 2 の送出上限で止まる<br>止まっている間は 10 ms 後に一覧を送出し直し<br>以後は間隔を 2 倍にする
    S->>R1: FLOW_CONTROL (状態 = 監視対象の一覧、受信者 2)
    S->>R2: FLOW_CONTROL (状態 = 監視対象の一覧、受信者 2)
    R2->>S: FLOW_CONTROL (状態 = 解除、送出上限)
```

Figure: multicast で監視対象が選ばれ、入れ替わるシーケンス

- 監視対象の受信者は、自身を含む一覧を受けるたびに、その時点の送出上限を 1 回返します。監視対象である間は、送出上限の更新も送ります。
- 送信者は、監視対象の送出上限で止まっている間、問い合わせと同じ間隔で一覧を送出し直します。
- 監視対象でない受信者も、容量を設定していれば、占有量に基づく抑制の要求と解除を送ります。監視対象でない受信者から NACK または抑制の要求を受けた送信者は、その受信者の余裕を 0 として扱い、次の受信報告を待たずに監視対象の候補にします。
- 受信者は、一覧を `flow_control_request_lifetime` (既定 1,000 ms) の間受け取らなかった場合、監視対象でなくなったものとして扱います。

## フロー制御の容量超過による切断と復帰

抑制の要求が送信者へ届くまでに届いた DATA によって、占有量が容量を超える場合の動作です。

```mermaid
sequenceDiagram
    participant S as 送信者
    participant R as 受信者
    participant RApp as 受信側の利用側

    S->>R: DATA
    Note over R: 登録すると占有量が容量を超える
    Note over R: DATA を破棄する<br>受信の状態を破棄する
    R->>RApp: 登録済みの POTR_EVENT_DATA
    R->>RApp: POTR_EVENT_DISCONNECTED
    S->>R: DATA / PING
    Note over R: 占有量が解除のしきい値を下回るまで破棄し<br>新しい通信として採用しない<br>(TCP は接続を確立しない)
    Note over R: 占有量が解除のしきい値を下回った
    S->>R: DATA / PING
    Note over R: 新しい通信として採用する
    R->>RApp: POTR_EVENT_CONNECTED
```

Figure: フロー制御の容量超過による切断と復帰のシーケンス

片方向 UDP の受信者は、採用しない間も抑制の要求の再送を続けます。

## close と登録済み通知

close は API の受付を停止して、受付済み操作と送信の完了を待ちます。  
通知の生成元が停止した後に通知キューを確定し、すべての登録済み通知を実行してから復帰します。  
close 中にコールバックが新たに送信を要求した場合は CANCELED で拒否します。

```mermaid
sequenceDiagram
    participant A as close 呼び出し元
    participant H as ハンドル制御
    participant W as 通信スレッド
    participant N as 通知専用スレッド
    A->>H: 受付停止、使用中参照の返却待ち
    H->>W: 登録済み送信の完了待ち、終了処理
    W->>N: 終了までに生成した通知を登録
    H->>W: 通知生成元の停止と join
    H->>N: キュー確定、登録済み通知の完了待ち
    N-->>H: 全通知の完了とスレッド終了
    H-->>A: 通信資源の回収とハンドル無効化
```

Figure: close 呼び出しと登録済み通知の処理シーケンス
