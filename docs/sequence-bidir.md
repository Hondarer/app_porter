# UDP 双方向通信のシーケンス

[通信シーケンスの一覧](sequence.md) へ戻ります。

## unicast_bidir 1:1 双方向通信

`POTR_TYPE_UNICAST_BIDIR` における双方向データ通信のシーケンスです。  
両端が独立したセッションを持ち、それぞれがデータ送受信・NACK・ヘルス チェックを行います。

```mermaid
sequenceDiagram
    autonumber
    participant A as Side A<br>(POTR_ROLE_SENDER)
    participant B as Side B<br>(POTR_ROLE_RECEIVER)

    rect rgb(240, 240, 240)
        Note over A,B: サービス開始
    end
    Note over A: potr_service_open()<br>bind(src_addr=A, src_port=PA)
    Note over B: potr_service_open()<br>bind(src_addr=B, src_port=PB)

    rect rgb(240, 240, 240)
        Note over A,B: 接続確立 (PING 往復と DATA による受信側の接続確立)
    end
    A->>B: PING (session=S_A, payload=UNDEFINED)
    Note over B: path_ping_state = NORMAL<br>remote_path_ping_state = UNDEFINED → 未接続<br>割り込み PING を送出
    B->>A: 割り込み PING (session=S_B, payload=NORMAL)
    Note over A: path_ping_state = NORMAL<br>remote_path_ping_state = NORMAL<br>→ POTR_EVENT_CONNECTED 発火

    A->>B: DATA (session=S_A, seq=0)
    Note over B: path_ping_state = NORMAL<br>remote_path_ping_state = UNDEFINED<br>→ remote_path_ping_state を NORMAL とみなす<br>→ POTR_EVENT_CONNECTED 発火 → POTR_EVENT_DATA 配送

    A->>B: 割り込み PING (session=S_A, payload=NORMAL)
    Note over B: すでに CONNECTED のため状態は変わらない<br>(この PING が DATA より先に届いた場合は、ここで CONNECTED を発火)

    rect rgb(240, 240, 240)
        Note over A,B: 双方向データ
    end
    A->>B: DATA (session=S_A, seq=1)
    B->>A: DATA (session=S_B, seq=0)
    Note over A,B: POTR_EVENT_DATA (各端で独立して発火)

    rect rgb(240, 240, 240)
        Note over A,B: パケット欠落と再送
    end
    A->>B: DATA (session=S_A, seq=2)
    A--xB: DATA (session=S_A, seq=3) [lost]
    A->>B: DATA (session=S_A, seq=4)
    Note over B: seq=3 の欠落検出
    B->>A: NACK (ack_num=3)
    A->>B: DATA (session=S_A, seq=3) [retransmit]
    Note over B: POTR_EVENT_DATA (seq=3, 4 の順)

    rect rgb(240, 240, 240)
        Note over A,B: 定周期のヘルス チェック (対称)
    end
    A->>B: 定周期 PING (session=S_A, seq_num=N,<br>payload=NORMAL)
    B->>A: 定周期 PING (session=S_B, seq_num=M,<br>payload=NORMAL)
```

Figure: unicast_bidir 1:1 双方向通信シーケンス

## 双方向 UDP の REJECT / 通知キュー超過後の割り込み PING

経路受信状態を未定義へ戻す切断では、状態が変わった場合に受信端が割り込み PING を要求します。対象は 1:1 と N:1 の双方向 UDP です。

```mermaid
sequenceDiagram
    autonumber
    participant A as Side A
    participant B as Side B<br>(1:1 または N:1)

    A->>B: DATA (session=S_A, seq=K+1) [K が欠落]
    B->>A: NACK (ack_num=K)
    alt A が通番 K を再送できない
        A->>B: REJECT (ack_num=K)
        Note over B: 有効な REJECT で受信状態を破棄<br>path_ping_state を UNDEFINED に更新
    else B の通知キューが容量超過
        Note over B: 受信状態を破棄<br>path_ping_state を UNDEFINED に更新
    end
    Note over B: 状態が変わった場合に割り込み PING を要求
    B->>A: 割り込み PING (session=S_B, seq_num=M,<br>payload に UNDEFINED を含む)
    Note over A: remote_path_ping_state の経路状態を更新
    Note over A,B: 変化しない REJECT と FIN の発火では割り込み PING を要求しない
```

Figure: 双方向 UDP の経路状態変化後の割り込み PING

## unicast_bidir N:1 サーバーでの接続と送受信

`POTR_TYPE_UNICAST_BIDIR_N1` のサーバーが、新規クライアントを受け付けて `peer_id` ごとに通信するシーケンスです。未知のピアからの初回 DATA はピアを生成せずに破棄し、初回 PING でピアを生成します。

```mermaid
sequenceDiagram
    autonumber
    participant CA as Client A
    participant S as Server<br>(RECEIVER / N:1)
    participant APP as アプリ

    Note over S: potr_service_open()<br>bind(dst_addr, dst_port)

    CA->>S: DATA (未知ピアの初回 DATA)
    Note over S: 未知ピアの DATA はピアを生成せず破棄

    CA->>S: PING (client session=C_A, payload=UNDEFINED)
    S->>S: session triplet で未知ピア判定<br>peer table に新規登録 (peer_id=1)<br>path_ping_state = NORMAL、remote = UNDEFINED → 未接続
    S->>CA: 割り込み PING (server session=S_1, payload=NORMAL)
    Note over CA: path_ping_state = NORMAL<br>remote_path_ping_state = NORMAL<br>→ POTR_EVENT_CONNECTED 発火

    CA->>S: DATA (client session=C_A, seq=0)
    Note over S: path_ping_state = NORMAL、remote = UNDEFINED<br>→ remote_path_ping_state を NORMAL とみなす
    S->>APP: callback(service_id, 1, POTR_EVENT_CONNECTED, NULL, 0)
    S->>APP: callback(service_id, 1, POTR_EVENT_DATA, data, size)

    CA->>S: 割り込み PING (client session=C_A, payload=NORMAL)
    Note over S: すでに CONNECTED のため状態は変わらない<br>(この PING が DATA より先に届いた場合は、ここで CONNECTED を通知)

    APP->>S: potr_service_send(handle, 1, reply, size, 0)
    S->>CA: DATA (server session=S_1, seq=0)

    APP->>S: potr_service_send(handle, POTR_PEER_ALL, notice, size, 0)
    S->>CA: DATA (peer_id=1 向け送信)
```

Figure: unicast_bidir N:1 サーバーでの接続と送受信

## unicast_bidir N:1 サーバーでの切断

サーバーは FIN 受信、`potr_peer_disconnect()`、またはヘルス チェック タイムアウトによりピア単位で切断を処理します。

```mermaid
sequenceDiagram
    autonumber
    participant CA as Client A
    participant S as Server
    participant APP as アプリ

    CA->>S: FIN
    S->>APP: callback(service_id, 1, POTR_EVENT_DISCONNECTED, NULL, 0)
    S->>S: peer table から peer_id=1 を削除

    APP->>S: potr_peer_disconnect(handle, 2)
    S->>CA: FIN
    S->>APP: callback(service_id, 2, POTR_EVENT_DISCONNECTED, NULL, 0)
    S->>S: peer table から peer_id=2 を削除
```

Figure: unicast_bidir N:1 サーバーでの切断

## unicast_bidir ヘルス チェック タイムアウトによる切断検知

`POTR_TYPE_UNICAST_BIDIR` において、相手側が停止した場合の切断検知シーケンスです。1:1 モードでは相手端単位、N:1 モードでは各 `peer_id` 単位で `last_recv_ts` を監視し、`health_timeout` 超過で切断を検知します。

```mermaid
sequenceDiagram
    autonumber
    participant A as Side A
    participant B as Side B<br>(停止)

    Note over A,B: 通信中

    A->>B: PING (ack_num=0, seq_num=N)
    Note over B: アプリケーションが停止<br>(パケットが一切到着しなくなる)
    Note over A: health_timeout 経過<br>last_recv_ts が更新されない<br>thread_recv_health_check_service() → DISCONNECTED
    Note over A: POTR_EVENT_DISCONNECTED 発火
```

Figure: unicast_bidir ヘルス チェック タイムアウトによる切断検知
