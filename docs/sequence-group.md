# GROUP および旧双方向 UDP 通信のシーケンス

[通信シーケンスの一覧](sequence.md) へ戻ります。

この文書は、GROUP 通信 (`unicast_raw_group`) のシーケンスと、移行期間中に残している旧双方向 UDP 種別 (`unicast_bidir`、`unicast_bidir_n1`) のシーケンスを示します。  
旧種別の節は、移行先の `unicast_group` を実装するフェーズで削除します。

## unicast_raw_group 送受信とピアの寿命 (事前共有鍵方式)

`POTR_TYPE_UNICAST_RAW_GROUP` では、すべての参加者が共通のサービス定義 (`port` と `members`) を読み、自局の `member_id` と役割 `POTR_ROLE_MEMBER` で 1 ハンドルだけ開きます。  
固定のメンバー (B) には開いた時点で `peer_id` を割り当てますが、受信状態は初回受信まで確保しません。範囲のメンバーの端局 (R) は、有効なパケットを受信して認識した時点で初めてピアと `peer_id` を作ります。  
`unicast_raw_group` では、有効な PING または DATA のどちらか一方を最初に受けた時点で `POTR_EVENT_CONNECTED` を通知します。

```mermaid
sequenceDiagram
    autonumber
    participant A as 固定局 A<br>(member_id=1)
    participant B as 固定局 B<br>(member_id=2)
    participant R as 範囲の端局 R<br>(member_id=3)
    participant APP as A のアプリ

    rect rgb(240, 240, 240)
        Note over A,R: サービス開始 (共通 port、1 ハンドル、1 ソケット/経路)
    end
    Note over A: potr_service_open(MEMBER, 1)<br>B 用 peer_id=1 を事前割り当て (受信状態は未確保)
    Note over B: potr_service_open(MEMBER, 2)<br>A 用 peer_id=1 を事前割り当て (受信状態は未確保)
    Note over R: potr_service_open(MEMBER, 3)<br>A, B 用 peer_id を事前割り当て

    rect rgb(240, 240, 240)
        Note over A,R: 初回送信と名乗り出 (RAW は B の起動や初回受信を待たない)
    end
    APP->>A: potr_service_send(handle, POTR_PEER_ALL, msg1, size, 0, &results)
    A->>B: DATA (member=1, session=S_A, seq=0)
    Note over A: 未認識の R は全員送信の対象外<br>total=1 (B=POTR_OK)

    R->>A: PING (member=3, session=S_R1, payload=UNDEFINED)
    Note over A: 9 段階の受信検査 (認証は確保前)<br>R 用 peer_id=2 を新規作成し受信状態を確保
    A->>APP: POTR_EVENT_PATH_CONNECTED (peer_id=2, path=0)
    A->>APP: POTR_EVENT_CONNECTED (peer_id=2)

    rect rgb(240, 240, 240)
        Note over A,R: 個別送信と全員送信 (宛先別に通番、送信セッション全体で tx_counter)
    end
    APP->>A: potr_service_send(handle, 2, reply, size, 0, NULL)
    A->>R: DATA (member=1, session=S_A, seq=0)
    APP->>A: potr_service_send(handle, POTR_PEER_ALL, msg2, size, 0, &results)
    A->>B: DATA (member=1, session=S_A, seq=1)
    A->>R: DATA (member=1, session=S_A, seq=1)

    rect rgb(240, 240, 240)
        Note over A,R: 範囲の端局 R の再起動 (学んだアドレスからの新セッション)
    end
    R->>A: PING (member=3, session=S_R2 > S_R1)
    Note over A: 未解放かつ学んだアドレス一致 → peer_id=2 を維持<br>受信状態と再送攻撃検出窓を作り直し、未送信データを破棄
    A->>APP: POTR_EVENT_PATH_DISCONNECTED (peer_id=2, path=0)
    A->>APP: POTR_EVENT_DISCONNECTED (peer_id=2)
    A->>APP: POTR_EVENT_PATH_CONNECTED (peer_id=2, path=0)
    A->>APP: POTR_EVENT_CONNECTED (peer_id=2)
```

Figure: unicast_raw_group の送受信とピアの寿命 (事前共有鍵方式)

## unicast_raw_group の切断と再参加

切断の種類によって、ピアと `peer_id` の残し方、未送信データの破棄、同じセッションを再び受け入れる条件が異なります。

- **RAW の欠番または受信ウィンドウ満杯**: 届かない通番だけを飛ばし、欠落の位置で切断と接続を通知してから、待たせていた DATA を渡します。固定の相手も範囲の端局も、ピア、`peer_id`、セッション、再送攻撃の検出の窓、未送信データ (および証明書方式の鍵) を残します。
- **監視の期限切れ**: 固定の相手は `peer_id` を残し、受信状態だけを解放します。認証の方式によらず、未送信データと証明書方式の鍵を残し、送信と PING を続けます。範囲の端局はピアを解放し、未送信データを捨てます。どちらも、受け取った最大の完全な番号より大きい番号のパケットを、すぐに受け入れます。
- **FIN**: 固定の相手は `peer_id` を残し、範囲の端局はピアを解放します。どちらも未送信データと証明書方式の鍵を捨てます。切断から `health_timeout` の間は、同じセッションのパケットを破棄します。この期限は、パケットを破棄しても延ばしません。期限の後は、受け取った最大の番号より大きい番号のパケットを受け入れます。

受け取った最大の番号は、時間では忘れません。相手の新しいセッションを受け入れた時点で、新しいセッションの番号に替えます。  
範囲の端局の番号は、(メンバー ID、セッション、最大の番号) の記録に `max_peers` 件まで残します。枠が足りなくなると、`health_timeout` の内にある FIN の記録以外を先に、古い順に捨てます。  
暗号化を無効にした構成では、番号を認証できないため、番号を比べません。

固定の相手のセッションの新旧の比較は、切断から `health_timeout` が過ぎた時点でやめます。その後は、開始時刻の小さい新しいセッションも受け入れます。時計が戻った直後に再起動した相手を受け入れるためです。

再び接続したときは、固定の相手は同じ `peer_id`、範囲の端局は新しい `peer_id` で通知します。

`potr_peer_disconnect()` は使えません (`POTR_ERR_UNSUPPORTED`)。相手を待たずに送り続ける種別で、接続の概念がないためです。

```mermaid
sequenceDiagram
    autonumber
    participant R as 範囲の端局 R<br>(member_id=3)
    participant A as 固定局 A<br>(member_id=1)
    participant APP as A のアプリ

    Note over A,R: 接続中 (peer_id=2, session=S_R1)

    rect rgb(240, 240, 240)
        Note over A,R: 相手からの FIN
    end
    R->>A: FIN (member=3, session=S_R1)
    A->>APP: POTR_EVENT_PATH_DISCONNECTED (peer_id=2, path=0)
    A->>APP: POTR_EVENT_DISCONNECTED (peer_id=2)
    Note over A: 未送信データを破棄し、R のピアを解放<br>FIN の記録 (member=3, session=S_R1, 最大の番号) を保存

    R->>A: DATA (member=3, session=S_R1) [同じセッション]
    Note over A: 切断から health_timeout の内 → 破棄 (期限は延ばさない)

    APP->>A: potr_service_send(handle, 2, msg, size, 0, NULL)
    Note over A: 解放済みの範囲の端局 → POTR_ERR_NOT_FOUND

    rect rgb(240, 240, 240)
        Note over A,R: 新しいセッションでの再参加<br>(期限の後は、同じセッションでも、最大の番号より大きいパケットで再参加できる)
    end
    R->>A: PING (member=3, session=S_R2 > S_R1)
    Note over A: 新規ピア (peer_id=3) を割り当て
    A->>APP: POTR_EVENT_PATH_CONNECTED (peer_id=3, path=0)
    A->>APP: POTR_EVENT_CONNECTED (peer_id=3)
```

Figure: unicast_raw_group の FIN による切断と再参加

## unicast_raw_group の閉塞、解除、再接続

`potr_service_block()` で相手を閉塞すると、最後に FIN を 1 回送り、以後は何も送らず、相手から届いたパケットを認証の前に破棄します。この FIN には `POTR_FLAG_FIN_TARGET_VALID` を付けないため、相手は、届いていない DATA を待たずに切断します。

```mermaid
sequenceDiagram
    autonumber
    participant APPA as A のアプリ
    participant A as 固定局 A<br>(member_id=1)
    participant B as 固定局 B<br>(member_id=2)
    participant APPB as B のアプリ

    Note over A,B: 接続中
    APPA->>A: potr_service_block(handle, B, POTR_BLOCK_ALL_PATHS)
    A->>B: FIN (完了目標なし)
    Note over A: B 宛ての未送信データを破棄
    A-->>APPA: POTR_OK
    A->>APPA: POTR_EVENT_PATH_DISCONNECTED、POTR_EVENT_DISCONNECTED
    B->>APPB: POTR_EVENT_PATH_DISCONNECTED、POTR_EVENT_DISCONNECTED

    B->>A: PING
    Note over A: 閉塞中 → 認証の前に破棄 (通信記録の結果は BLOCKED)
    APPA->>A: potr_service_send(handle, B の peer_id, ...)
    A-->>APPA: POTR_ERR_BLOCKED

    APPA->>A: potr_service_unblock(handle, B, POTR_BLOCK_ALL_PATHS)
    A-->>APPA: POTR_OK
    APPA->>A: potr_peer_connect(handle, B)
    A->>B: PING
    A-->>APPA: POTR_OK
    Note over B: FIN による切断から health_timeout の内は、<br>同じセッションの PING を破棄する
    A->>B: PING (health_timeout の後の定期の PING)
    B->>APPB: POTR_EVENT_PATH_CONNECTED、POTR_EVENT_CONNECTED
    B->>A: PING (新しい相手への即時の PING)
    A->>APPA: POTR_EVENT_PATH_CONNECTED、POTR_EVENT_CONNECTED
```

Figure: unicast_raw_group の閉塞、解除、再接続

B は A の閉塞を知らず、定期の PING を送り続けます。A が解除した後に届いた B の PING でも、A は接続を通知します。

固定の相手は `peer_id` を維持します。範囲の端局はピアを解放し、閉塞の記録に残したアドレスで、以後のパケットを破棄します。閉塞した範囲の端局と同じセッションのパケットが、記録にない別の経路のアドレスから届いた場合は、認証に合格した後に、そのアドレスも記録に加えます。

証明書方式では、閉塞によって相手の鍵を破棄します。解除の後は、鍵の確立からやり直します。開始側の局で `potr_peer_connect()` を呼び出すと、再試行の時刻を待たずに鍵の確立を始めます。始めた鍵の確立に相手の応答がまだない場合は、同じ ClientHello を送り直し、次の再試行までの間隔をその時点から数え直します。

## unicast_raw_group の証明書方式ハンドシェイク

証明書方式では、DTLS の開始側を次の規則で一意に決めます。

- 固定のメンバーどうしは、`member_id` が小さい側が開始します。
- 範囲の端局は、`member_id` の大小にかかわらず固定のメンバーへ開始します。

認証前の DTLS ハンドシェイクは、認証済みピアの枠 (`max_peers`) とは別の仮の枠 (`max_peers` 個) で管理します。  
仮の枠に入る前に、切断した相手の記録とセッションの新旧を検査します。FIN で切断した相手の同じセッションのハンドシェイクは、切断から `health_timeout` の間は受け付けず、仮の枠も使いません。  
開始側は、鍵を確立していない相手へ、`health_interval` ごとにハンドシェイクを試みます。FIN を受けた後も、期限を待たずに試みます。相手が新しいセッションなら、すぐに鍵を確立します。  
固定の相手の監視の期限が切れた場合は、いまの鍵で送信を続けながら、同じ間隔でやり直します。始めたハンドシェイクは、相手からの受信が戻っても最後まで進め、完了した時点で新しい鍵に替えます。途中でやめると、相手だけが新しい鍵に替わり、双方の鍵が食い違うためです。  
相手の証明書は、メンバーに `cert_name` があれば、CA 検証と `pinned_certs` との一致のどちらを満たした場合も名前を照合し、一致しなければ拒否します。`cert_name` を省略したメンバーは、CA 検証では `peer_names` で照合し、`pinned_certs` に一致した場合は受理します。  
ハンドシェイク完了後に新しい範囲の端局のピアを作りますが、`cert_pending_notify` を立てた状態では全員送信の対象やアドレス検索に含めず、後続の最初の有効な PING または DATA で `POTR_EVENT_CONNECTED` を通知します。

```mermaid
sequenceDiagram
    autonumber
    participant R as 範囲の端局 R<br>(member_id=3, 開始側)
    participant A as 固定局 A<br>(member_id=1, 応答側)
    participant APP as A のアプリ

    Note over R,A: R は member_id の大小にかかわらず常に開始側
    R->>A: HANDSHAKE (ClientHello, member=3, session=S_R1)
    Note over A: 記録・セッション新旧検査 → 仮の枠を確保<br>member=3 の証明書の検証準備<br>(cert_name、省略時は peer_names または pinned_certs)
    A->>R: HANDSHAKE (ServerHello / Certificate / ...)
    R->>A: HANDSHAKE (Certificate / Finished)
    A->>R: HANDSHAKE (Finished)
    Note over A: DTLS 完了: 向きごとの秘密を exporter で導出<br>R 用 peer_id を作成 (cert_pending_notify=1)
    Note over A: 完了直後は health スレッドを起こして PING を送出
    R->>A: PING または DATA (確立済みの鍵で保護)
    Note over A: cert_pending_notify=0、受信状態を確保
    A->>APP: POTR_EVENT_PATH_CONNECTED (peer_id, path=0)
    A->>APP: POTR_EVENT_CONNECTED (peer_id)
```

Figure: unicast_raw_group の証明書方式ハンドシェイク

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

    APP->>S: potr_service_send(handle, 1, reply, size, 0, NULL)
    S->>CA: DATA (server session=S_1, seq=0)

    APP->>S: potr_service_send(handle, POTR_PEER_ALL, notice, size, 0, NULL)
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
