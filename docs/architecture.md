# アーキテクチャー設計

## 概要

porter は、アプリケーションと UDP / TCP ソケット層の間に抽象レイヤーを置き、非同期送受信・再送制御・ヘルス チェックを透過的に提供します。  
アプリケーションは `potr_service_open()` または `potr_service_open_from_config()` でサービスを開き、送信側は `potr_service_send(handle, peer_id, ...)` を呼び出すだけで、内部スレッドが送受信・再送・ヘルス チェックをすべて担います。1:1 モードおよび他通信種別では `peer_id` に `POTR_PEER_NA` を指定し、`unicast_bidir` の N:1 モードでは接続中ピアの `peer_id` を指定します。

## ハンドルの寿命と通知の実行

公開ハンドルは、通信コンテキストから分離した軽量な制御情報を指します。  
登録表で検証し、ハンドル単位の受付状態と使用中参照を保護してから通信コンテキストへ到達します。  
登録表の保護は検索と登録に限定し、API 本体や送信待ちの間は保持しません。  
終了済みの制御情報はライブラリ存続中保持し、アドレス再利用による古いハンドルの誤認を防ぎます。

通知先を持つハンドルでは専用通知スレッドを起動します。  
受信・ヘルス チェック・ピア切断の処理は、状態と通知内容を確定してから動的通知キューへ登録します。  
通知スレッドは内部状態のロックを保持せずに利用者のコールバックを実行するため、コールバック内のブロッキング送信中も I/O が進行します。  
通知ノードを再利用し、DATA と PATH 状態はコールバック復帰まで有効な領域に保持します。  
フロー制御が有効な場合 (容量を設定した場合)、通知スレッドは DATA のコールバックからの復帰の直後に占有量を減算し、解除のしきい値を下回ったときは、その場でフロー制御パケット (解除と新しい送出上限) を送出します。容量を設定していない受信側は、占有量を数えず、通知スレッドはフロー制御パケットを送出しません。

正常 close は受付を停止し、受付済み API と送信の完了を待って通信スレッドを停止します。  
通知生成元がなくなった後にキューを確定し、登録済み通知の完了と通知スレッドの終了を待って資源を回収します。

通知領域の確保失敗時は永続する異常理由を設定し、送信キューの空き待ちとチケット待ちを失敗で解除します。  
open 時に予約した異常通知ノードを先行通知の末尾に登録し、追加確保なしで原因を一度通知します。  
close の状態と異常理由は分けて管理し、close 中の失敗も同じ回収手順へ合流させます。

```mermaid
flowchart LR
    API[公開 API] --> H[登録検証と使用中参照]
    H --> C[通信コンテキスト]
    C --> Q[動的通知キュー]
    Q --> N[通知専用スレッド]
    N --> U[利用者コールバック]
    U --> API
```

Figure: ハンドルの寿命と非同期通知の実行関係

## 役割モデル

porter は通信の参加者を **送信者 (SENDER)** と **受信者 (RECEIVER)** に区別します。

Table: porter 通信参加者の役割定義

| 役割 | 説明 |
|---|---|
| SENDER | `potr_service_send()` でデータを送出します。ヘルス チェック PING を送信します。 |
| RECEIVER | 到着したパケットをコールバックで上位層へ渡します。NACK で再送を要求します。 |
| MEMBER | GROUP (`unicast_raw_group`) の参加者です。GROUP は、片方向の種別の性格 (RAW かどうか、送り始める条件、再送の有無) を変えずに、参加者が送受信のポートを 1 つに共用する構成です。共通の `port` と名簿 `members` を共有し、各局は 1 ハンドルで送信と受信を行います。ある局から別の局への送信は、逆向きの送信と独立しています。 |

1:1 (ユニキャスト) 通信では送信者 1 : 受信者 1 の構成となります。  
1:N (マルチキャスト・ブロードキャスト) 通信では送信者 1 : 受信者 N の構成となります。

### unicast_bidir における役割の解釈

`POTR_TYPE_UNICAST_BIDIR` には **1:1 モード** と **N:1 モード** があります。

- 1:1 モードでは、両端が送受信・NACK・ヘルス チェックを独立して行います。`POTR_ROLE_SENDER` / `POTR_ROLE_RECEIVER` は設定上のラベルであり、データ方向そのものを制約しません
- N:1 モードでは、サーバー側は `src_addr` を省略した `POTR_ROLE_RECEIVER` として開かれ、クライアントごとの状態はピア テーブルで管理されます

Table: unicast_bidir のモード別 Role の意味

| モード | Role / 設定の意味 |
|---|---|
| 1:1 | `POTR_ROLE_SENDER` は `src_addr:src_port` で bind し、`dst_addr:dst_port` へ送信する側。`POTR_ROLE_RECEIVER` は `dst_addr:dst_port` で bind し、必要に応じて送信元を学習して返信する側 |
| N:1 | サーバーは `POTR_ROLE_RECEIVER` として `dst_addr:dst_port` で待ち受けます。各クライアントは従来どおり `src_addr` を持つ `unicast_bidir` エンドポイントとして接続します。 |

> UDP は無接続であるため、1:1 モードではどちらの端が先に `potr_service_open_from_config()` / `potr_service_open()` を呼び出しても動作に違いはありません。N:1 モードではサーバーが受信ソケットを先に開いて待ち受ける運用が自然です。

### TCP 通信種別における役割の解釈

`POTR_TYPE_TCP` / `POTR_TYPE_TCP_BIDIR` では Role は **TCP 接続方向のみ** を意味します。

Table: TCP 通信種別における Role の役割とデータ送受信

| Role | TCP の役割 | データ送受信 |
|---|---|---|
| `POTR_ROLE_SENDER` | TCP クライアント (`connect()`) | tcp: 送信のみ / tcp_bidir: 送受信 |
| `POTR_ROLE_RECEIVER` | TCP サーバー (`listen()` → `accept()`) | tcp: 受信のみ / tcp_bidir: 送受信 |

UDP は無接続のため先に開いた方が待機するだけですが、TCP では RECEIVER が先に `potr_service_open_from_config()` / `potr_service_open()` を呼び出して `listen()` に入っている必要があります。  
TCP 通信種別の到達範囲は 1:1 のみであり、相手が複数の場合は相手ごとにサービスを定義します。

## スレッド構成

### 送信者のスレッド

```mermaid
flowchart TD
    subgraph アプリケーション
        PSS["potr_service_send()"]
    end

    subgraph porter["porter ライブラリ (送信者)"]
        Q["送信キュー<br>(リングバッファ 1024 要素)"]
        ST["送信スレッド"]
        RT["受信スレッド"]
        HT["ヘルス チェック スレッド"]
        SOCK["UDP ソケット"]
    end

    PSS -->|"エレメントを push"| Q
    Q -->|"pop → パケット構築"| ST
    ST -->|"sendto<br>(DATA / PING / 再送)"| SOCK
    SOCK -->|"recvfrom<br>(NACK / REJECT / FIN)"| RT
    RT -->|"再送要求・REJECT 通知"| ST
    HT -->|"sendto (PING)<br>片方向は最後の PING 基準<br>(RAW の 3 種は最後の PING / DATA 基準)<br>双方向は一定間隔で送信"| SOCK
```

Figure: 送信者のスレッド構成

Table: 送信者 (SENDER) のスレッド構成と役割

| スレッド | 役割 |
|---|---|
| 送信スレッド | 送信キューからエレメントを取り出し、DATA パケットを構築して全パスへ送信します。キューに同時にある複数の DATA パケットは、パスごとに 1 回の一括の送信で送ります (「送信スレッドのまとめ送り」参照)。受信スレッドが渡した再送は、新しい DATA より先に送ります。送信の速さを制限する場合は、送れる量がたまるまで待ちます (「送信の速さの制限」参照)。 |
| 受信スレッド | NACK / REJECT / FIN / FIN_ACK などの制御パケットを処理し、送信スレッドへの再送の受け渡し・close 完了通知・DISCONNECTED 発火を行います。 |
| ヘルス チェック スレッド | 非 TCP は 1 サービス 1 本。一定間隔で PING を送信します。RAW の片方向 (type 1-3) だけは、最後の有効 DATA 送信時刻も監視し、DATA の送信中は PING を送信しません。 |

### 送信スレッドのまとめ送り

送信スレッドは、送信キューに同時にある複数の外側パケットを、経路ごとに 1 回の呼び出しで送ります。  
外側パケットごとに送信を呼び出すと、呼び出しごとのカーネルの処理 (TCP ではセグメントの送り出しと受信側の起床) が処理件数を下げるためです。

Table: まとめ送りの方式

| 通信種別 | 1 回の呼び出しで送るもの |
|---|---|
| `tcp`、`tcp_bidir` | 外側パケットを封緘して連結したバイト列を、1 回の書き込みで送ります。 |
| UDP のすべての通信種別 (RAW、一対多、`unicast_bidir_n1`、`unicast_raw_group` を含む) | 外側パケットごとのデータグラムを、1 回の一括の送信 (`cplat_socket_watch_sendto_multi()`) で送ります。Linux は `sendmmsg()` を 1 回呼び、Windows は `sendto()` を先頭から順に繰り返します。 |

- 外側パケットの組み立ての規則は変えません。分割されたメッセージの断片は 1 件で 1 つの外側パケットにし、分割されていないエントリは、待ちなしで後続の単体エントリを同じ外側パケットへ詰めます。メッセージの境界はまたぎます。
- 待ち時間は足さず、キューが空になった時点で集めた分を送ります。パッキングの待ち (`pack_wait`) を設定し、先頭が分割されていないメッセージの場合は、従来どおり待ち合わせて 1 個の外側パケットを送ります。
- 1 回にまとめる数の上限は 16 個で、封緘後の外側パケットの最大長との積が 64 [KiB] を超える場合は数を下げます。2 個未満になる設定では、まとめ送りを使いません。
- 1 回にまとめる数は、相手から受けた送出上限までに送出できる数を超えません。送出上限の判定はまとめ送りの前に 1 回だけ行うためです。
- 複数の経路では、経路ごとに、同じ通番の外側パケット列を 1 回ずつ送ります。経路ごとに封緘するため、送出通番の割り当て順は、経路の数とまとめる数の積の範囲でずれます。この積は、受信側の再送攻撃の検出の窓 (直近 4,096 個の送出番号) より小さく保ちます。
- `unicast_bidir_n1` のサーバーと `unicast_raw_group` は、同じピア宛てに続く外側パケットだけをまとめます。別のピア宛てのエントリが来た時点で、集めた分を送ります。`unicast_bidir_n1` で抑制中のピア宛てに保留したエントリは、1 個ずつ送ります。
- UDP では、送れたかどうかによらず、まとめた外側パケットをすべて送信ウィンドウに登録します。送れなかった外側パケットは、受信側の再送の要求で送り直します。RAW の通信種別では再送しないため、欠落になります。
- UDP の一括の送信が一部だけを送って戻った場合は、残りを先頭から順に 1 個ずつの送信で 1 回ずつ試みます。一括の送信は、途中で失敗した理由を返さないためです。
- `unicast_bidir` と `unicast_bidir_n1` の送出上限の相乗りは、まとめた外側パケットの先頭にだけ載せます。

### 受信者のスレッド

受信者が起動するスレッドは **受信スレッド 1 本のみ** です。  
ただし `POTR_TYPE_UNICAST_BIDIR` の RECEIVER は、SENDER と同等のスレッド構成 (送信スレッド・ヘルス チェック スレッドを含む 3 本) を起動します (後述「unicast_bidir のスレッド構成」参照)。

受信スレッドが担う処理:

- DATA パケットの受信・受信ウィンドウへの格納・フラグメント結合・通知キューへの登録
- 欠番検出と NACK 送出 (reorder_timeout > 0 の場合は待機後に送出)
- RAW モードで届かない通番を飛ばしたときの、`POTR_EVENT_DISCONNECTED` と `POTR_EVENT_CONNECTED` の発火
- FIN / REJECT パケット受信による `POTR_EVENT_DISCONNECTED` 発火
- ヘルス チェック タイムアウト監視による `POTR_EVENT_DISCONNECTED` 発火 (届いているパケットを読み終えてから判定する)
- 欠番を待つ期限の監視 (`reorder_timeout` の実効値が 0 でない場合): 期限を過ぎたら、NACK を送出するか、RAW モードでは届かない通番を飛ばす
- 再送を待つ期限の監視: 先頭の欠番の再送が届かない間、NACK を送り直し、期限を過ぎたら切断する (`POTR_EVENT_DISCONNECTED` 発火)

### unicast_bidir のスレッド構成

#### 1:1 モード

`POTR_TYPE_UNICAST_BIDIR` の 1:1 モードでは、両端が対称な 3 スレッド構成を持ちます。

```mermaid
flowchart TD
    subgraph アプリケーション
        PSS["potr_service_send(peer_id=POTR_PEER_NA)"]
        CB["コールバック"]
    end

    subgraph porter["porter ライブラリ (unicast_bidir 1:1)"]
        Q["送信キュー<br>(リングバッファ 1024 要素)"]
        ST["送信スレッド"]
        RT["受信スレッド"]
        HT["ヘルス チェック スレッド"]
        SOCK["UDP ソケット<br>(bind 済み)"]
        NQ["通知キュー"]
        NT["通知専用スレッド"]
    end

    PSS -->|"エレメントを push"| Q
    Q -->|"pop → パケット構築"| ST
    ST -->|"sendto<br>(DATA / 再送)"| SOCK
    HT -->|"sendto (PING)<br>一定間隔と、経路の受信状態の変化時に送信"| SOCK
    SOCK -->|"recvfrom<br>(DATA / NACK / REJECT / PING)"| RT
    RT -->|"再送要求（NACK）・REJECT 通知"| ST
    RT -->|"経路の受信状態が変わると起こす"| HT
    RT -->|"通知内容を登録"| NQ
    NQ -->|"登録順に取り出す"| NT
    NT -->|"DATA / CONNECTED / DISCONNECTED"| CB
```

Figure: unicast_bidir 1:1 のスレッド構成

#### N:1 サーバー モード

N:1 モードではサーバー側に 1 つの共有スレッド群があり、各ピアの状態は `peer_id` ごとにピア テーブルへ分離して保持されます。

```mermaid
flowchart TD
    subgraph アプリケーション
        PSS["potr_service_send(peer_id)"]
        CB["コールバック"]
    end

    subgraph porter["porter ライブラリ (unicast_bidir N:1 サーバ)"]
        Q["送信キュー<br>(共有)"]
        PT[("peer table<br>(max_peers)")]
        ST["送信スレッド"]
        RT["受信スレッド"]
        HT["ヘルス チェック スレッド"]
        SOCK["UDP ソケット<br>(dst_addr:dst_port で bind)"]
        NQ["通知キュー"]
        NT["通知専用スレッド"]
    end

    PSS -->|"peer_id 付きで push"| Q
    Q -->|"pop → peer_id で送信先解決"| ST
    ST -->|"peer_id ごとの send_window / 送信先参照"| PT
    ST -->|"sendto(peer ごとの dest_addr)"| SOCK
    SOCK -->|"recvfrom(DATA / NACK / REJECT / PING)"| RT
    RT -->|"認証成功後に session triplet でピア検索 / 新規作成"| PT
    RT -->|"通知内容を登録"| NQ
    NQ -->|"登録順に取り出す"| NT
    NT -->|"DATA / CONNECTED / DISCONNECTED<br>(peer_id 付き)"| CB
    HT -->|"全ピアを巡回"| PT
    HT -->|"PING 送信"| SOCK
```

Figure: unicast_bidir N:1 サーバーのスレッド構成

Table: N:1 サーバー モードのスレッド構成と役割

| スレッド | 役割 |
|---|---|
| 送信スレッド | 共有送信キューから `peer_id` 付きエレメントを取り出し、対応するピアの送信先へ送信します。同じピア宛てに続く DATA パケットは、1 回の一括の送信で送ります。`POTR_PEER_ALL` は `potr_service_send()` 呼び出し時点で全ピア分に展開されます。 |
| 受信スレッド | `recvfrom` 後に暗号化必須判定と GCM 認証を行い、成功したパケットだけをセッション識別子 (`session_tv_sec` + `session_tv_nsec` + `session_id`) でピア特定します。未知セッションは DATA / PING のみ新規ピア作成対象とします。 |
| ヘルス チェック スレッド | 非 TCP の共有 1 本が接続中の各ピアを巡回し、`health_interval` に従って PING を送信し、`health_timeout` 超過で個別に切断を検知します。双方向 UDP ではこの定周期 PING が接続確立の前提であり、実効 `health_interval = 0` のままでは `CONNECTED` しません。 |

### TCP / TCP_BIDIR のスレッド構成

TCP では接続確立・再接続を担う **connect スレッド** (RECEIVER 側では **accept スレッド**) が追加されます。  
接続確立後に send / recv / health スレッドを起動し、切断後は recv / health スレッドを停止する「接続ライフサイクル管理」を担います。

#### TCP SENDER のスレッド

path 数 N (最大 `POTR_MAX_PATH = 8`) の例。各 path に独立した connect・recv・health スレッドが起動します。  
送信スレッドは 1 本だけ起動し、全アクティブ path への送信を担います。  
送信スレッドは、番号によらず、最初に接続した path の connect スレッドが起動します。全 path で共有するため、その path の切断や起動途中の失敗では停止せず、サービスを閉じるときに停止します。

```mermaid
flowchart TD
    subgraph アプリケーション
        PSS["potr_service_send()"]
    end

    subgraph porter["porter ライブラリ (TCP SENDER)"]
        CT0["connect スレッド #0"]
        CTN["connect スレッド #N-1"]
        Q["送信キュー<br>(リングバッファ)"]
        ST["送信スレッド"]
        RT0["recv スレッド #0<br>(PING / DATA)"]
        RTN["recv スレッド #N-1<br>(PING / DATA)"]
        HT0["health スレッド #0"]
        HTN["health スレッド #N-1"]
        S0["TCP ソケット #0"]
        SN["TCP ソケット #N-1"]
    end

    PSS --> Q
    CT0 -->|"connect()"| S0
    CTN -->|"connect()"| SN
    Q -->|"pop → パケット構築"| ST
    ST -->|"send (DATA)"| S0
    ST -->|"send (DATA)"| SN
    HT0 -->|"send (PING)"| S0
    HTN -->|"send (PING)"| SN
    S0 -->|"recv (PING)"| RT0
    SN -->|"recv (PING)"| RTN
    RT0 -->|"経路の受信状態が変わると起こす"| HT0
    RTN -->|"経路の受信状態が変わると起こす"| HTN

    NOTE["DATA 受信は POTR_TYPE_TCP_BIDIR 時のみ"]
    RT0 -.- NOTE
    RTN -.- NOTE
```

Figure: TCP SENDER のスレッド構成 (path 数 = N の例)

Table: TCP SENDER のスレッド構成と役割

| スレッド | 数 | 役割 |
|---|---|---|
| connect スレッド | N | path ごとに起動。`connect()` で接続を確立し、成功したら recv / health スレッドを起動します。切断後は `reconnect_interval` 待機して再試行します。閉塞している path では、解除するまで接続を始めません。再接続を無効にしている場合も、解除した後に 1 回接続を試みます。 |
| 送信スレッド | 1 | 全 path 共有。送信キューからエレメントを取り出し、全アクティブ path にループ送信します。各 path の送信前に `potr_internal_tcp_check_writable()` (`cplat_socket_watch_wait_writable()` の無待機確認) で書き込み可能を確認し、バッファー満杯の path は、他 path へ書き込めた場合に限り今回のパケット列を飛ばします (どの path にも書き込めない場合は、空きを待って書き込みます)。キューにある複数の DATA パケットは、path ごとに連結して 1 回の送信で書き込みます ([プロトコル](protocol.md) のパッキングの動作を参照)。 |
| recv スレッド | N | path ごとに起動。相手の PING を受信した時刻と経路の受信状態を記録し、状態が変わると health スレッドを起こします。`tcp_health_timeout` 以内に相手の PING を受信しない場合は、接続断と判定します。TCP 接続断を検知したら `tcp_active_paths` をデクリメントし、0 になった時点で `POTR_EVENT_DISCONNECTED` を発火します。 |
| health スレッド | N | path ごとに起動。`tcp_health_interval` 周期と、経路の受信状態が変わったときに、PING を送信します。PING に要求と応答の区別はなく、相手も同じ条件で送信します。 |

**スレッド数の合計** (SENDER、path 数 N のとき):

Table: TCP SENDER のスレッド種別と合計数

| スレッド種別 | 数 |
|---|---|
| connect スレッド | N |
| 送信スレッド | 1 (全 path 共有) |
| recv スレッド | N |
| health スレッド | N |
| **合計** | **3N + 1** |

#### TCP RECEIVER のスレッド

```mermaid
flowchart TD
    subgraph アプリケーション
        CB["コールバック"]
    end

    subgraph porter["porter ライブラリ (TCP RECEIVER)"]
        AT0["accept スレッド #0"]
        ATN["accept スレッド #N-1"]
        RT0["recv スレッド #0"]
        RTN["recv スレッド #N-1"]
        HT0["health スレッド #0"]
        HTN["health スレッド #N-1"]
        LS0["TCP listen ソケット #0"]
        LSN["TCP listen ソケット #N-1"]
        CS0["TCP 接続ソケット #0"]
        CSN["TCP 接続ソケット #N-1"]
        NQ["通知キュー"]
        NT["通知専用スレッド"]
    end

    AT0 -->|"accept() 待機"| LS0
    ATN -->|"accept() 待機"| LSN
    AT0 -->|"接続確立後に起動"| CS0
    ATN -->|"接続確立後に起動"| CSN
    CS0 -->|"recv (DATA / PING)"| RT0
    CSN -->|"recv (DATA / PING)"| RTN
    HT0 -->|"send (PING)"| CS0
    HTN -->|"send (PING)"| CSN
    RT0 -->|"経路の受信状態が変わると起こす"| HT0
    RTN -->|"経路の受信状態が変わると起こす"| HTN
    RT0 -->|"通知内容を登録"| NQ
    NQ -->|"登録順に取り出す"| NT
    NT -->|"DATA / CONNECTED / DISCONNECTED"| CB
    RTN -->|"DATA / DISCONNECTED"| CB
```

Figure: TCP RECEIVER のスレッド構成 (path 数 = N の例)

Table: TCP RECEIVER のスレッド構成と役割

| スレッド | 数 | 役割 |
|---|---|---|
| accept スレッド | N | path ごとに起動。`listen()` ソケットで `accept()` を待機し、接続確立後に recv / health スレッドを起動します。 |
| recv スレッド | N | path ごとに起動。ヘッダー読み取り → ペイロード読み取りの 2 ステップで受信します。`recv_window_mutex` で保護しながら `potr_internal_window_recv_push()` で重複排除します。相手の PING を受信した時刻と経路の受信状態を記録し、状態が変わると health スレッドを起こします。`tcp_health_timeout` 以内に相手の PING を受信しない場合は、接続断と判定します。 |
| health スレッド | N | path ごとに起動。TCP SENDER の health スレッドと同じ動作です。 |

#### TCP_BIDIR のスレッド構成

両端が対称なスレッド構成 (connect スレッド × N + 送信 + 受信 × N + ヘルス チェック × N) を持ちます。

Table: TCP および TCP_BIDIR のスレッド構成比較

| 通信種別 | Role | connect スレッド | 送信スレッド | recv スレッド | health スレッド |
|---|---|---|---|---|---|
| TCP | SENDER | N 本 (connect/再接続) | 1 本 (最初の接続後に起動) | N 本 (接続後起動) | N 本 (接続後起動) |
| TCP | RECEIVER | N 本 (accept ループ) | × | N 本 (接続後起動) | N 本 (接続後起動) |
| TCP_BIDIR | SENDER | N 本 (connect/再接続) | 1 本 (最初の接続後に起動) | N 本 (接続後起動) | N 本 (接続後起動) |
| TCP_BIDIR | RECEIVER | N 本 (accept ループ) | 1 本 (最初の接続後に起動) | N 本 (接続後起動) | N 本 (接続後起動) |

#### TCP 接続管理

**CONNECTED / DISCONNECTED イベントの発火条件**

アクティブ path 数 (`tcp_active_paths`) をカウンターで管理します。  
カウンターの更新は `tcp_state_mutex` で保護します。

Table: TCP 接続イベントの発火条件

| イベント | 発火条件 |
|---|---|
| `POTR_EVENT_CONNECTED` | アクティブ path 数が 0 → 1 になった時 (最初の 1 本が接続した瞬間) |
| `POTR_EVENT_DISCONNECTED` | アクティブ path 数が 1 → 0 になった時 (全 path が切断された瞬間) |

2 本目以降の接続確立・切断では上記イベントは発火しません。

**部分切断時のセッション継続**

残存する path が存在する間は `session_id` / `session_tv_*` を保持し続けます。  
再接続した path は既存セッションに合流するため、`POTR_EVENT_CONNECTED` は再発火しません。  
全 path が切断した時点で `session_tv_*` をリセットし、次回の接続は新セッションとして扱います (`POTR_EVENT_CONNECTED` が再発火します)。

RECEIVER 側は、接続時のセッション識別子 (`session_tv_sec + session_tv_nsec + session_id`) が既知のセッションと一致した場合にセッション初期化をスキップして既存コンテキストに合流します。

**送信スレッドのバッファー満杯対策**

単一の送信スレッドが、`tcp_write_all_paths()` から全 path に逐次 `tcp_write_path()` を呼び出すため、特定 path の TCP 送信バッファーが満杯になると他 path への送信も遅延します。  
これを避けるため、各 path への書き込みの前に `potr_internal_tcp_check_writable()` (`cplat_socket_watch_wait_writable()` の無待機確認) で書き込み可能かを確認し、書き込み不可の path は、他 path へ書き込めた場合に限り今回のパケット列を飛ばします (他 path への冗長送信で補完)。どの path にも書き込めない場合は、空きを待って書き込みます。  
path を飛ばし、かつその path の警告を抑制していないときに WARNING ログを 1 回出力し、その path を書き込み可能と判定した回数の累計が `POTR_TCP_BUF_FULL_SUPPRESS_COUNT` (10) に達するまで、同じ path の警告を抑制します (`buf_full_suppress_cnt[POTR_MAX_PATH]`)。書き込み不可の判定は数えません。

### トレースのスレッド

トレース設定ファイルのパスを受け取ったサービスは、通信種別と役割によらず、トレースのスレッドを 1 本持ちます。パスがないサービスでは作りません。  
通信スレッドは、観測したパケットをメモリ上の領域に複製するだけで、ファイルへ書き込みません。

Table: 通信記録におけるスレッドの役割

| スレッド | 役割 |
|---|---|
| 通信スレッド (送信、受信、ヘルス チェック、connect) | 送出の結果、または受信検証の結果が確定した時点で、パケット 1 個につき 1 件の記録を、未出力の記録の領域に加えます。空きがなければ、欠落として数えます。 |
| トレースのスレッド | トレース設定ファイルの変更を 1 秒ごとに確かめます。記録が有効な間は、未出力の記録をまとめて記録ファイルに書き、世代を管理します。診断出力も、このスレッドと、サービスを開閉するスレッドだけが行います。 |

- 記録していない間は、記録点の処理を、アトミックの読み取り 1 回で終えます。サービスがトレース設定ファイルのパスを受け取っていない場合は、ポインターの確認だけで終えます。
- トレースのスレッドは、通信に使う排他を取得しません。通信の停滞で書き出しが止まることと、書き出しの停滞で通信が止まることを防ぐためです。
- 起動は、サービスを開く処理が、通信スレッドの起動の前に行います。最初のパケットから記録するためです。
- 終了は、サービスを閉じる処理が、通信スレッドの停止の後に行います。FIN と FIN_ACK も記録に残すためです。最長 2 秒待っても終わらない場合は、スレッドを切り離します。切り離したスレッドは、自分の資源だけを使い、書き込みが戻った後に自分で解放します。

## コンポーネント構成

サービスの開始処理は、資源の所有と起動順序を管理する部分と、通信経路を準備する部分に分けています。  
受信処理は、パケットを受け入れる条件の検証を分離し、セッションや受信ウィンドウを更新する前に呼び出します。  
セッション採用と FIN 制御は受信状態の更新として集約します。  
再送と順序整列は受信状態ビュー経由で 1:1 と N:1 が共有します。  
構成済みスロットへのパケット振り分けも共有し、受信ループはソケット I/O とピア解決を担当し、タイムアウト時と TCP の受信状態変化時に監視処理を呼びます。

Table: porter コンポーネントの責務と境界条件一覧

| 実装 | 責務 | 境界で守る条件 |
|---|---|---|
| `api/potr_service_open.c` | 設定検証、コンテキストの確保、スレッド起動、失敗時の資源解放 | 起動完了後にハンドルを呼び出し元へ返却 |
| `api/api_open_paths.c` | 通信方式の選択、送信先設定 | 方式別の準備結果を呼び出し側へ伝達 |
| `api/api_open_paths_udp.c` | UDP 各方式のソケットと経路の準備 | 登録済みソケットは途中失敗時もコンテキストが所有 |
| `api/api_open_paths_tcp.c` | TCP の listen 準備と送信側アドレスの解決 | 送信側の接続ソケットは接続管理が生成 |
| `api/api_open_paths_common.c` | IPv4 の解決・解析と結果コードの変換 | 方式間で同じエラー分類を使用 |
| `infra/potr_send_limiter.c` | 送信の速さの制限の残量の計算と排他 | 待機、スレッド、ソケットを扱わない |
| `infra/potr_socket_io.c` | ソケットへの書き込みと読み取り、送れた長さの残量からの差し引き | 送るかどうかは判定しない |
| `thread/potr_connect_thread.c` | TCP 接続・再接続の管理、接続の登録、通知、接続後スレッド管理 | 受信側はセッション確立ロック、受信ロックの順で取得 |
| `thread/thread_connect_prepare.c` | 接続待機、接続元照合、先読み、セッション比較 | 新規接続ソケットは成功時に所有権を返し、比較は共有状態を更新しない |
| `thread/potr_recv_thread.c` | ソケット受信、ピア解決、監視処理の呼び出し | 認証成功後に受信状態を更新する |
| `thread/thread_recv_health.c` | N:1・1:1 の受信期限監視、TCP の PING 起床判断 | 既存の受信スレッドから呼び、N:1 の health 起床はピアのロック解放後に行う |
| `thread/thread_recv_validate.c` | 暗号化要件、GCM 認証、UDP 送信元の照合 | 認証失敗は `POTR_ERR_PROTOCOL`、送信元照合は採用可否を返す |
| `thread/thread_recv_slot.c` | 1:1／N:1 の受信状態参照、フラグメント結合、展開、DATA 配信 | 順序整列済みのエレメントを受け取り、データの所有権は移動しない |
| `thread/thread_recv_session.c` | セッション triplet の採用判定、経路切断、PING 受信状態の更新、送信元学習 | 旧セッションでは受信状態を変更しない |
| `thread/thread_recv_fin.c` | pending FIN の判定、`FIN_ACK` 送受信、FIN による切断 | 判定と発火を分離し、`recv_window_mutex` 保持中は発火しない |
| `thread/thread_recv_window.c` | ウィンドウ投入、NACK の送出、NACK への応答 (再送の受け渡し、REJECT)、リオーダー | ループへ個別の状態操作を公開せず、NACK への応答と順序整列を入口関数へ集約する |
| `thread/thread_recv_dispatch.c` | 構成済みスロットへの FIN / REJECT / DATA / PING 振り分け | ピア検索と mutex は呼び出し側が担当する |
| `trace/trace_point.c` | 観測したパケットの識別情報と本文を、1 件の記録に詰める | 記録していない間は何もしない。検証に失敗した入力では、読み取れない項目を有効にしない |
| `trace/trace_recorder.c` | トレースのスレッドの実行、記録の開始と停止、停滞の検出、サービスを閉じるときの打ち切り | 通信の結果とイベントを変えず、失敗は診断出力だけに残す |
| `trace/trace_buffer.c` | 未出力の記録の保持、使用率による抑制の開始と解除、欠落の計数 | 上限を超えて確保しない。未出力の記録を、新しい記録のために捨てない |
| `trace/trace_monitor.c` | トレース設定ファイルの変更の検出、読み直し、誤りがある間の猶予 | 自分のサービスの項目だけを検査する |
| `trace/trace_file.c`、`trace/trace_format.c` | 記録ファイルの作成と世代管理、pcapng のブロックの組み立て | 所有者だけが読み書きできる権限で作成する。過去の起動のファイルを削除しない |

表のパスは `prod/libsrc/porter/` を起点とします。  
分割した関数の契約は同じディレクトリの私有ヘッダーへ記載し、公開 API やライブラリ内共有 API には追加しません。

```mermaid
flowchart TD
    subgraph api["api"]
        potr_service_open["potr_service_open"]
        api_open_paths["api_open_paths"]
        api_open_paths_udp["api_open_paths_udp"]
        api_open_paths_tcp["api_open_paths_tcp"]
        api_open_paths_common["api_open_paths_common"]
        potr_service_open_from_config["potr_service_open_from_config"]
        potr_service_send["potr_service_send"]
        potr_service_close["potr_service_close"]
    end

    subgraph thread["thread"]
        potr_recv_thread["potr_recv_thread"]
        thread_recv_validate["thread_recv_validate"]
        thread_recv_slot["thread_recv_slot"]
        thread_recv_session["thread_recv_session"]
        thread_recv_fin["thread_recv_fin"]
        thread_recv_window["thread_recv_window"]
        thread_recv_dispatch["thread_recv_dispatch"]
        thread_recv_health["thread_recv_health"]
        potr_send_thread["potr_send_thread"]
        potr_health_thread["potr_health_thread"]
        potr_connect_thread["potr_connect_thread"]
        thread_connect_prepare["thread_connect_prepare"]
    end

    subgraph protocol["protocol"]
        packet["packet<br>(パケット構築・解析)"]
        window["window<br>(スライディングウィンドウ)"]
        seqnum["seqnum<br>(通番管理)"]
        config["config<br>(設定ファイル解析)"]
    end

    subgraph infra["infra"]
        potr_send_queue["potr_send_queue<br>(リングバッファ)"]
        potr_trace["potr_trace<br>(トレーサー取得)"]
    end

    subgraph trace["trace"]
        trace_point["trace_point<br>(記録点)"]
        trace_recorder["trace_recorder<br>(トレースのスレッド)"]
        trace_buffer["trace_buffer<br>(未出力の記録)"]
        trace_monitor["trace_monitor<br>(設定の監視)"]
        trace_file["trace_file / trace_format<br>(記録ファイル)"]
    end

    subgraph cplat["cplat"]
        net["net<br>(socket・endpoint・byteorder)"]
        subgraph compress["compress"]
            compress_mod["compress<br>(raw DEFLATE)"]
        end
        subgraph crypto["crypto"]
            crypto_mod["crypto<br>(AES-256-GCM)"]
        end
    end

    CTX[("potr_context<br>(セッション全状態)")]

    potr_service_open -->|"生成・初期化"| CTX
    potr_service_open -->|"経路準備"| api_open_paths
    api_open_paths -->|"UDP 方式別準備"| api_open_paths_udp
    api_open_paths -->|"TCP 準備"| api_open_paths_tcp
    api_open_paths -->|"宛先解析"| api_open_paths_common
    api_open_paths_udp --> api_open_paths_common
    api_open_paths_tcp --> api_open_paths_common
    api_open_paths_udp --> net
    api_open_paths_tcp --> net
    api_open_paths_common --> net
    potr_service_open_from_config -->|"委譲"| potr_service_open
    potr_service_send -->|"エレメント push"| potr_send_queue
    potr_service_close -->|"スレッド停止・解放"| CTX

    potr_send_thread --> packet
    potr_send_thread --> window
    potr_send_thread --> compress_mod
    potr_send_thread --> crypto_mod
    potr_send_thread --> potr_send_queue
    potr_send_thread -->|"送信"| net

    potr_connect_thread -->|"接続・先読み・比較"| thread_connect_prepare
    potr_connect_thread -->|"先読みパケットの解析"| packet
    thread_connect_prepare --> net
    potr_recv_thread --> packet
    potr_recv_thread -->|"受信状態参照・DATA 配信"| thread_recv_slot
    thread_recv_slot --> compress_mod
    potr_recv_thread -->|"認証・送信元照合"| thread_recv_validate
    potr_recv_thread -->|"セッション採用・経路切断"| thread_recv_session
    potr_recv_thread -->|"構成済みスロットへ振り分け"| thread_recv_dispatch
    thread_recv_dispatch -->|"FIN 判定・切断発火"| thread_recv_fin
    thread_recv_dispatch -->|"再送・順序整列"| thread_recv_window
    thread_recv_dispatch -->|"セッション採用・経路学習"| thread_recv_session
    potr_recv_thread -->|"TCP の FIN 判定・切断発火"| thread_recv_fin
    potr_recv_thread -->|"リオーダー期限切れ"| thread_recv_window
    potr_recv_thread -->|"受信期限・TCP 状態変化"| thread_recv_health
    thread_recv_health -->|"切断・パス状態同期"| thread_recv_session
    thread_recv_health -->|"切断時の初期化"| window
    thread_recv_window --> window
    thread_recv_window --> seqnum
    thread_recv_window --> packet
    thread_recv_window -->|"制御パケットの認証タグ生成"| crypto_mod
    thread_recv_window -->|"整列済みデータの配信"| thread_recv_slot
    thread_recv_window -->|"経路学習・経路状態同期"| thread_recv_session
    thread_recv_window -->|"pending FIN 到達"| thread_recv_fin
    thread_recv_fin -->|"経路切断"| thread_recv_session
    thread_recv_validate --> crypto_mod
    potr_recv_thread -->|"受信"| net
    potr_send_thread -->|"送出の結果"| trace_point
    potr_recv_thread -->|"受信検証の結果"| trace_point
    trace_point --> trace_recorder
    trace_recorder --> trace_buffer
    trace_recorder --> trace_monitor
    trace_recorder --> trace_file
    thread_recv_window -->|"NACK / REJECT"| net
```

Figure: porter コンポーネント構成

## セッション コンテキスト (potr_context)

porter の全状態は `potr_context` 構造体 (`potr_context *` の実体) に集約されます。  
この構造体はアプリケーションには不透明 (opaque) であり、内部実装のみがアクセスします。

Table: potr_context が保持する情報カテゴリ

| カテゴリ | 保持する情報 |
|---|---|
| 設定 | サービス定義 (通信種別・アドレス・ポート・暗号化鍵)、グローバル設定 (ウィンドウ サイズ・ヘルス チェック間隔) |
| ソケット | 最大 8 パス分 (`POTR_MAX_PATH`) の UDP ソケット (`cplat_socket` 型) |
| スレッド | 受信・送信・ヘルス チェック スレッド ハンドル |
| ウィンドウ | 送信ウィンドウ・受信ウィンドウ (各パケットのコピーを保持。RAW モードの送信ウィンドウは通番だけを管理し、コピーを保持しない) |
| 送信キュー | ペイロード エレメントのリング バッファー (1024 要素) |
| 送信の速さの制限 | 残量、最後に増やした時刻、速度、集中許容量 (`send_limiter`。上限を設定しない場合と、DATA を送らない役割では未使用) |
| セッション状態 | 自セッション ID / 相手セッション ID・開始時刻 |
| 接続状態 | `health_alive` (1: 疎通中、0: 未接続または切断) |
| ヘルス チェック | 最終送信時刻・最終受信時刻 (パス別) |
| フラグメント バッファー | フラグメント結合用バッファー (`max_message_size` バイト) |
| 圧縮バッファー | 展開作業バッファー (`max_message_size` バイト) |
| 暗号バッファー | 暗号化の作業バッファー (`max_payload` + 16 バイト) と、復号の作業バッファー (`max_payload` と 1,376 バイトの大きいほう) |
| 受信バッファー | 受信した 1 パケットを置くバッファー (ヘッダー長 + `max_payload` と 1,376 バイトの大きいほう)。UDP では、受け取れる大きさを超えたことを見分けるため、1 バイト多く確保する |
| NACK 重複抑制 | 送信ウィンドウの位置ごとの、最後の再送の記録 (送出番号、経路の数、時刻)。REJECT は、直近の 1 件を記録する |
| 受け入れた最大の送出番号 | 相手のセッションから受け入れたパケットの最大の送出番号。NACK のペイロードに載せる |
| 送出が拒まれている宛先 | UDP の送出を OS に拒まれている宛先ごとの、最後に診断ログへ出力したエラーと時刻、拒まれた件数 (path ごとに最大 1,024 件)。`udp_send_mutex[i]` で保護する |
| 欠番の待機の状態 | 待っている欠番の通番と期限、RAW モードで PING または FIN が示した送信済みの終わりと、飛ばした欠番の通知の状態 (`recv_gap`) |

> **TCP 通信種別について**: `POTR_TYPE_TCP` / `POTR_TYPE_TCP_BIDIR` では以下の追加フィールドを保持します。
>
> | フィールド | 説明 |
> |---|---|
> | `tcp_listen_sock[POTR_MAX_PATH]` | RECEIVER の listen ソケット (path ごと) |
> | `tcp_conn_fd[POTR_MAX_PATH]` | アクティブ接続ソケット (path ごと) |
> | `tcp_active_paths` | アクティブ TCP path 数 (0 = 全切断) |
> | `tcp_send_mutex[POTR_MAX_PATH]` | TCP `send()` の排他制御 (path ごと。送信スレッド・health スレッド・recv スレッドの競合防止) |
> | `recv_window_mutex` | recv_window 保護 (複数 recv スレッドが同一 recv_window に並行アクセスするための排他制御) |
> | `connect_thread[POTR_MAX_PATH]` | connect / accept スレッド ハンドル (path ごと) |
> | `health_mutex[POTR_MAX_PATH]` / `health_wakeup[POTR_MAX_PATH]` | health スレッドのスリープ制御 (path ごと) |
> | `tcp_lifecycle_mutex[POTR_MAX_PATH]` | 接続世代 (ソケット、登録、解除オブジェクト) の公開と閉じる要求の保護 (path ごと。短時間だけ保持) |
> | `tcp_state_mutex` / `tcp_state_cv` | `tcp_active_paths` カウンター・経路状態・PING 受信時刻の保護、connect スレッドへの切断通知用 |
> | `tcp_last_ping_recv_at[POTR_MAX_PATH]` | PING の最終受信時刻 (monotonic。path ごと。両端の recv スレッドが監視) |
> | `buf_full_suppress_cnt[POTR_MAX_PATH]` | 送信バッファー満杯 WARNING ログの抑制カウンター (path ごと) |
> | `tcp_connection_number` | 接続の番号。すべての経路が切れるたびに 1 増える (`send_window_mutex` で保護) |
> | `tcp_has_unconfirmed` / `has_undelivered` | 届いたことを確かめるための記録 (`tcp_has_unconfirmed` は `send_window_mutex` で保護し、`has_undelivered` は再送を行う UDP でも使うアトミック変数。[FIN 待ち合わせ仕様](fin-ordering.md#tcp-close-の戻り値の決定) を参照) |
> | `tcp_ended_cv` | 接続の終わりの確定を知らせる条件変数 (`tcp_state_mutex` と組み合わせる) |
> | `tcp_drain_generation[POTR_MAX_PATH]` | 相手が閉じるまで読む接続世代 (path ごと。`tcp_lifecycle_mutex[i]` で保護) |
> | `tcp_drain_fd[POTR_MAX_PATH]` / `tcp_drain_watch[POTR_MAX_PATH]` | 公開をやめた後に、相手が閉じるまで読むソケットと、その登録 (path ごと。connect スレッドだけが使用) |

> **unicast_bidir について**: 1:1 モードの `POTR_ROLE_RECEIVER` は送信ウィンドウ・送信キュー・送信スレッド・ヘルス チェック スレッドも保持します。N:1 モードではさらに `is_multi_peer`、`peers`、`max_peers`、`peers_mutex` などの共有管理情報を持ち、各ピアの詳細状態は `potr_internal_peer_context` に分離されます。

### UDP ソケットの bind

UDP のソケットは、片方向の共通の宛先の受信者を除き、ほかのソケットが同じアドレスとポートを開けないように `cplat_socket_bind_udp_exclusive()` で bind します。

Table: 種別と役割ごとの bind するアドレスと、ポートの扱い

| 種別 | 役割 | アドレス | ポート | 独占か共有か |
|---|---|---|---|---|
| `unicast`、`unicast_raw` | 送信者 | `src_addrN` | `src_port` | 独占 |
| `unicast`、`unicast_raw` | 受信者 | `dst_addrN` | `dst_port` | 独占 |
| `multicast`、`multicast_raw`、`broadcast`、`broadcast_raw` | 送信者 | `src_addrN` | `src_port` | 独占 |
| `multicast`、`multicast_raw`、`broadcast`、`broadcast_raw` | 受信者 | `INADDR_ANY` | `dst_port` | 共有 |
| `unicast_bidir` | 送信者 | `src_addrN` (省略時は `INADDR_ANY`) | `src_port` | 独占 |
| `unicast_bidir` | 受信者 | `dst_addrN` (省略時は `INADDR_ANY`) | `dst_port` | 独占 |
| `unicast_bidir_n1` | サーバー | `dst_addrN` (省略時は `INADDR_ANY`) | `dst_port` | 独占 |
| `unicast_raw_group` | 参加者 | 自局のアドレス | `port` | 独占 |

- 送信者が経路ごとのアドレスに bind するのは、`INADDR_ANY` では、同じ `src_port` を使う 2 つ目以降の経路を開けないためです。
- 片方向の受信者は、1 台の複数の受信者が同じ共通の宛先を受け取れるように、`cplat_socket_set_reuse_address()` で共有を指定します。指定に失敗した場合は、サービスを開く処理を失敗させます。

1 台のコンピューターで同じポート番号を使える組み合わせは、[UDP のポートの独占と共有](config.md#udp-のポートの独占と共有) を参照してください。

### 非ブロッキング通信・世代所有・解除オブジェクト

`libporter` が管理するすべてのソケットは、通信開始前に `cplat_socket_watch_attach()` で登録して非ブロッキングのまま運用し、ブロッキングへ戻しません。

- **UDP**: `udp_watch[i]` とサービス共通の解除オブジェクト `recv_cancel` を使用し、送信は `udp_send_mutex[i]` の下で `potr_internal_udp_sendto()` (100 [ms] 絶対期限、延長なし、短い送信は `POTR_ERR_IO`) と、DATA のまとめ送りの `potr_internal_udp_sendto_multi()` (同じ期限の規則、一部だけ送れた場合の残りは 1 個ずつ 1 回ずつ試行) に統一します。終了を知らせる FIN は `potr_internal_udp_sendto_fin()`、閉塞を知らせる FIN は `potr_internal_udp_sendto_block_fin()` で送ります。サービスを閉じる期限を過ぎた後は、FIN 以外の送出は OS へ 1 回だけ渡し、送信の空きを待ちません。FIN は、期限を過ぎた後も最大 100 [ms] 待ちます。
- **UDP の送出の失敗**: 送出を OS に拒まれたことは、`potr_internal_udp_send_refusal_note()` が、経路と宛先の組ごとに診断ログへ残します。出力の契機は [UDP の送出の失敗の診断ログ](api.md#udp-の送出の失敗の診断ログ) のとおりで、送出のたびに判定するため、出力のためのスレッドやタイマーはありません。再送をしない種別では、送信スレッドが、外側パケットごとにすべての経路で拒まれたかを調べ、そのパケットにデータを載せたエントリを `POTR_ERR_IO` の失敗として送信キューへ記録します。
- **TCP 接続世代**: 接続管理スレッドが経路 `i` の接続世代 (`tcp_conn_generation[i]`, `tcp_conn_watch[i]`, `tcp_conn_cancel[i]`) を所有します。停止要求は `potr_internal_tcp_conn_request_close()` により `tcp_lifecycle_mutex[i]` の下で閉じる状態を設定して `tcp_conn_cancel[i]` へ通知します (送信用ロック `tcp_send_mutex[i]` は取得しません)。相手の FIN を処理した受信スレッドは、全経路へ停止要求を出します。自局が FIN_ACK を待っている間は、停止要求の代わりに、その時点の接続世代を `tcp_finished_generation[i]` に記録し (`tcp_recv_mutex` で保護)、その世代の接続では FIN_ACK だけを処理します。解放 (`potr_internal_tcp_conn_release()`) は受信・ヘルス チェック終了後に `tcp_send_mutex[i]` -> `tcp_lifecycle_mutex[i]` の順で取得し、公開解除後に `watch_detach` -> `socket_close` -> `cancel_dispose` の順で行います。
- **FIN_ACK を返した TCP 接続の閉じ方**: FIN_ACK を返した受信スレッドは、停止要求の前に `potr_internal_tcp_conn_set_drain_all()` で、全経路の接続世代を `tcp_drain_generation[i]` に記録します (`tcp_lifecycle_mutex[i]` で保護)。記録した世代の解放では、ソケットを閉じずに `tcp_drain_fd[i]` と `tcp_drain_watch[i]` へ移します。接続管理スレッドは、その経路を有効な経路の数から除いた後 (最後の経路では、接続の終わりを確定した後) に、ロックを保持せずに `potr_internal_tcp_conn_drain()` を呼び出し、相手が閉じるまで読んで捨ててから閉じます。条件と上限は [FIN 待ち合わせ仕様](fin-ordering.md#tcp-fin_ack-を返した側は相手が閉じるまで読んでから閉じる) を参照してください。
- **TCP のロックの取得順**: 複数のロックを重ねて取得する場合の順は、`potr_context.h` の `tcp_recv_mutex` の説明で定めます。`tcp_send_mutex[i]` は、相手が読まない間、送信可能を待って保持し続けるため、`tcp_state_mutex` を保持したまま取得しません。経路の選択は、`tcp_lifecycle_mutex[i]` の下で接続の有無を確かめます。
- **閉じる期限**: TCP と、送信側で届いたことを確かめる UDP で使います。期限は、サービスを閉じるスレッドが 1 回だけ公開し、各スレッドは `potr_internal_close_remaining()` でロックを取得せずに確かめます。この関数は、期限で待機または書き込みを打ち切る場合に、打ち切りを `close_timed_out` へ記録します。記録せずに期限を過ぎたかだけを調べる場合は、`potr_internal_close_is_expired()` を使います。UDP の確認の問い合わせは、1 つの相手または 1 つのパケットを送る前ごとに期限を調べ、過ぎていれば残りを送りません。DATA を送る役割の TCP の `potr_service_close()` は、相手の FIN_ACK を受けないまま打ち切りが記録された場合に、どのスレッドが打ち切ったかによらず `POTR_ERR_TIMEOUT` を返します。UDP の戻り値は [UDP の閉じる処理と結果](api.md#udp-の閉じる処理と結果) を参照してください。
- **TCP の接続の終わりと次の接続の順序**: 最後の経路が切れたとき、接続管理スレッドは、`tcp_recv_mutex`、`tcp_state_mutex`、`send_window_mutex` を順に保持した 1 つの区間で接続の終わりを確定します。この区間で、有効な経路の数を 0 にし、接続の番号 (`tcp_connection_number`) を増やし、確認を待つデータを確かめられないデータとして記録し、送受信の状態を初期化します。次の接続の鍵の確立と公開も `tcp_recv_mutex` を保持して行うため、この区間が終わるまで始まりません。閉じる途中の経路だけが残っている間につながった経路は、前の接続へ加えずに、`tcp_ended_cv` で接続の終わりを待ちます。前のセッションの経路が残る間に、相手の新しいセッションを受け入れた場合も、同じ記録を行います。
- **送信キューのデータと接続の対応**: 送信キューの各エントリは、登録した時点の接続の世代 (`drop_epoch`) を持ちます。送信 API は、接続の有無を確かめる前に世代を読みます。送信スレッドは、世代が替わったエントリを、送信の速さの制限とフロー制御の待機に入る前に捨て、異なる世代のエントリを 1 つのパケットにまとめません。このため、切れた接続のデータを次の接続で送りません。
- **鍵の確立の間に保持するロック**: 証明書方式の TCP は、鍵を確立するための通信と待機の間、`certificate_mutex` を保持しません。鍵の確立は関数内の状態で行い、成功した場合だけ `certificate_mutex` を取得して差し替えます。このため、鍵を確立している間も `potr_service_send()` はすぐに `POTR_ERR_DISCONNECTED` を返します。サービスを閉じる処理は、受付済みの API の完了を待つ前に、接続の準備 (接続の試行と鍵の確立) へ打ち切りを通知します。
- **解除通知と Windows 構成**: 有効な解除オブジェクトへの `cplat_socket_wait_cancel_signal()` は常に `CPLAT_OK` を返し、OS の起床通知が失敗しても待機側の最大 50 [ms] ごとの内部確認で解除を検出します。Windows の `cplat_socket_watch` は登録ごとに 3 つの手動リセット イベントとロックを用い、内部スレッドを生成しません。
- **送信待機と時刻記録**: `cplat_socket_watch_wait_writable()` が `CPLAT_OK` を返しても切断やエラーの場合があるため送信成功とせず、必ず再送信の結果で判定します。部分入出力時は処理済みバイト数を反映し、TCP の途中送信失敗後は対象世代へ閉じる要求を発行します。`last_ping_send_ms` と `last_valid_data_send_ms` は送信成功時のみ更新し、`flow_last_data_send_ms` (1:1 / N:1) は送出試行時刻として全経路失敗時も更新します (時計取得失敗時は前回値保持)。

## クロスプラットフォーム抽象化

ソケットに関するプラットフォーム差異は `cplat` の `net` カテゴリが吸収します。  
porter はソケット型・無効値・初期化・クローズのいずれについても Linux / Windows の違いを意識しません。

> [!NOTE]
> 移行前は `potr_context.h` が `PotrSocket` 型や `POTR_INVALID_SOCKET`、`WSAStartup()` / `close()` と `closesocket()` の違いを porter 側で吸収していましたが、通信を cplat の `net` カテゴリへ移行したことで、これらは porter の関心事から外れました。
> 詳細は [cplat のネットワーク (net) 機能仕様](../../cplat/docs/functional-spec/net.md) を参照してください。

`potr_context.h` は、ソケット以外の残るプラットフォーム差異を引き続き抽象化します。

Table: プラットフォーム抽象化の型と定義

| 機能 | Linux | Windows |
|---|---|---|
| スレッド型 | `cplat_thread *` | `cplat_thread *` |
| ミューテックス型 | `cplat_local_lock *` | `cplat_local_lock *` |
| 条件変数型 | `cplat_condvar *` | `cplat_condvar *` |
| 単調時間 (ヘルス チェック用) | cplat 経由 `clock_gettime(CLOCK_MONOTONIC, ...)` | cplat 経由 `QueryUnbiasedInterruptTimePrecise()` |
| カレンダー時刻 (セッション ID 用) | cplat 経由 `clock_gettime(CLOCK_REALTIME, ...)` | cplat 経由 `GetSystemTimePreciseAsFileTime()` |
| 呼び出し規約 (`POTRAPI`) | (なし) | `__stdcall` |
| 暗号化 (`crypto` モジュール) | OpenSSL EVP AES-256-GCM | Windows CNG (BCrypt) AES-256-GCM |

## データフロー概要

### 送信フロー

```
アプリ
 | potr_service_send(peer_id, data, size, flags)
 ▼
[圧縮] --- flags に POTR_SEND_COMPRESS が指定された場合、メッセージ全体を raw DEFLATE 圧縮
 |
[フラグメント化] --- データが max_payload を超える場合に分割
 |                    各フラグメントにエレメントヘッダー (6 バイト) を付与
 |
[送信キュー push] --- ペイロード エレメントとしてキューへ格納
 |                    1 メッセージ分の断片は登録用ロックの下で連続して格納 (並行送信で交互に並ばない)
 |                    各エレメントに登録順の番号 (チケット) を付与
 |                    POTR_SEND_BLOCKING なし: 全断片分の空きがなければ 1 つも格納せず POTR_ERR_FULL
 |                    POTR_SEND_BLOCKING あり: 空きを待って格納 → 最後の断片の完了を待ち、自身の断片の結果を返す
 ▼
[送信スレッド] --- キューから pop
 |               相手が「止める状態」(抑制を要求している、または送出上限に達している) の間は、
 |               新しい DATA の送出を待つ (フロー制御)
 |               自局の未出力の通信記録が多い間も、新しい DATA の送出を待つ (RAW モードを除く)
 |               送信の速さを制限する場合は、残量が足りるまで待つ (RAW モードを除く)
 |               複数エレメントを 1 パケットにパッキング
 |               seq_num 付与・送信ウィンドウに登録
 |               送出経路ごとに tx_counter 採番・送信時刻を取得
 |               暗号化有効時: AES-256-GCM 暗号化 (nonce = session_id + tx_counter)
 ▼
[UDP sendto] --- 選択中グループのパスへ送信 (最大 8 経路、切り戻し中は 2 グループ)
```

### 受信フロー

```
[UDP recvfrom] --- 各パスのソケットから受信
 |
[検証] --- service_id 照合 → 不一致は破棄
 |         送信元 IP フィルタ → 不一致は破棄
 |         暗号化有効時は POTR_FLAG_ENCRYPTED 必須 (未認証状態では HANDSHAKE 以外を破棄)
 |         AES-256-GCM 復号・認証タグ検証 (AAD = 96 バイト ヘッダー全体)
 |         (平文・認証失敗パケットは即座に破棄)
 |         リプレイ対策: 送信元セッションごとの直近 4,096 個の完全な送出番号を照合 (既出・範囲外は破棄)
 |         セッション識別 → 旧セッションは破棄、新セッションはウィンドウリセット
 |                          (RAW モードは、待たせていた DATA を渡してからリセット)
 |                          (UDP の 1:1 では、リセットの前に DISCONNECTED を発火し、経路の受信状態を不定へ戻す)
 |
[種別振り分け]
 +- DATA      --→ 受信ウィンドウへ格納
 |                 【通常モード】欠番検出 → NACK 送出 → 再送待機
 |                               (reorder_timeout > 0 の場合: 待機タイマー開始 → 期限後に NACK)
 |                 【RAW モード】欠番検出 → 待機タイマー開始 (省略時 10 ms) → 期限後に欠番だけを飛ばす
 |                               → DISCONNECTED と CONNECTED を発火 → 待たせていた DATA を取り出し
 |                 ↓ 連続した通番が揃った段階で順番に取り出し
 |                フラグメント結合・展開
 |                取り出した DATA パケットごとに、送出上限の更新と送り終えた相手への通知を判定 (フロー制御)
 |                  (容量、OS の受信バッファー、両端の window_size による許可数の最も小さい値)
 |                 ↓
 |                通知キューの占有量へ加算 (フロー制御が有効な場合)
 |                  要求のしきい値を超えたら抑制の要求を送出 / 容量を超えるなら破棄して DISCONNECTED
 |                 ↓
 |                コールバック POTR_EVENT_DATA
 |                 ↓ 復帰
 |                占有量から減算。解除のしきい値を下回ったら解除 (新しい送出上限を載せる) を送出
 |
 +- PING      --→ 最終受信時刻を更新 (双方向は経路の受信状態が変わると PING を送出、片方向は送出しない)
 |                 【通常モード】seq_num を上限に欠番を一括 NACK
 |                               (reorder_timeout > 0 の場合: 各欠番にタイマー確認を適用)
 |                 【RAW モード】seq_num > next_seq の場合 待機タイマー開始 → 期限後に欠番を飛ばす
 |                               → DISCONNECTED と CONNECTED を発火
 |
 +- REPORT    --→ 片方向・一対多の送信者が受信者ごとの経路状態を更新 (優先グループ判定に使用)
 |                 送信者は、載っている送出上限が、保持している値より先へ進んでいれば更新する
 |
 +- FLOW_CONTROL --→ 送信側は、抑制の要求と解除のときだけ送出上限を上書きする
 |                 (抑制の要求の期限と理由を更新し、解除なら取り消して、送信スレッドへ通知する)
 |                 送出上限を運ばない印が立っている抑制の要求と解除では、送出上限を変えない
 |                 問い合わせ (状態 4) は送出上限を運ばない
 |                 上限なし (状態 5) を受けた送信側は、その相手に送出上限がないものとして扱う (有効な要求は取り消さない)
 |                 (multicast / broadcast の送信者は、受信者の全員の送出上限を保持)
 |                 再送を行う UDP の送信側は、載っている番号で、受け取りの確認と未達の判定を行う
 |                 問い合わせ (状態 4) を受けた受信側は、その時点の状態と送出上限を 1 回返す
 |                 欠けている DATA があれば、続けて NACK を送出する
 |
 +- HANDSHAKE --→ 証明書方式の OpenSSL メモリ BIO へ投入し、応答があれば全経路へ送出
 |
 +- KEY       --→ 一対多の証明書方式で受信者がグループ鍵を復号して保存し、KEY_ACK を返す
 |
 +- KEY_ACK   --→ 一対多の証明書方式の送信者が、受信者の受け取りを記録する
 |                 配った受信者の全員の返信がそろえば、次の鍵に切り替える
 |
 +- FIN       --→ 必要なら pending_fin
 |                target 到達後に POTR_EVENT_DISCONNECTED 発火 (TCP は FIN_ACK を返送し、全経路の接続を終える。自局が FIN_ACK を待つ間は残す)
 |
 +- NACK      --→ 直近の再送の重複でなければ、送信ウィンドウから該当パケットを検索
 |                 存在すれば送信スレッドへ再送を渡す / 存在しなければ REJECT 送出
 |
 +- REJECT    --→ POTR_EVENT_DISCONNECTED 発火 (受信者側)
```

## フロー制御

受信側の通知キューの占有量に基づいて、送信側が新しい DATA の送出を止めます。  
受信側は、抑制の要求と解除に加えて送出上限を知らせ、送信側は送出上限に達したら自分で止まります。  
送信側は、相手から最初の通知 (送出上限、または「上限なし」) を受けるまで、初期の幅 (4 パケット) を超える DATA を送出しません (`multicast` と `broadcast` の送信者を除きます)。  
`unicast`、`multicast`、`broadcast`、`unicast_bidir`、`unicast_bidir_n1` の受信側は、容量の設定によらず、OS の受信バッファーに収まる数 (受信バッファーの幅) で送出上限を抑えます。送出上限は、両端の `window_size` の小さいほうも超えません。`multicast` と `broadcast` では、受信者の全員が送出上限を知らせ、送信側は、除外していない全員の送出上限を守ります。  
パケットの形式と判定の条件は [プロトコル仕様](protocol.md) の「フロー制御」、設定は [設定ファイル仕様](config.md) の「フロー制御の設定」を参照してください。

```mermaid
sequenceDiagram
    participant SA as 送信側の利用側
    participant ST as 送信スレッド
    participant RT as 受信側の受信スレッド
    participant NT as 受信側の通知スレッド
    participant RA as 受信側の利用側

    Note over ST: 最初の通知までは、初期の幅 (4 パケット) を超えて送出しない<br>(multicast と broadcast の送信者を除く)
    RT->>ST: FLOW_CONTROL (解除、最初の送出上限)
    SA->>ST: potr_service_send()
    ST->>RT: DATA
    RT->>NT: 通知キューへ登録 (占有量へ加算)
    Note over RT: 前回知らせた範囲の半分以上を受信した
    RT->>ST: FLOW_CONTROL (解除、送出上限の更新)
    Note over RT: 占有量が要求のしきい値を超えた
    RT->>ST: FLOW_CONTROL (抑制の要求、送出上限)
    Note over ST: 新しい DATA の送出を待つ
    NT->>RA: POTR_EVENT_DATA
    RA-->>NT: 復帰 (占有量から減算)
    RT->>ST: FLOW_CONTROL (抑制の要求の再送、再送周期ごと)
    Note over NT: 占有量が解除のしきい値を下回った
    NT->>ST: FLOW_CONTROL (解除、新しい送出上限)
    Note over ST: 送出上限まで送出を再開する
```

Figure: フロー制御の送出上限の通知と、抑制の要求と解除

Table: フロー制御におけるスレッドの役割

| スレッド | フロー制御での役割 |
|---|---|
| 受信側の受信スレッド | DATA の登録時に占有量へ加算します。要求のしきい値を超えたら抑制の要求を送出し、再送周期ごとに再送します。容量を超える DATA は破棄し、その相手を切断します。相手を採用した後の最初の送出上限と、順序どおりに受信した DATA パケットごとの送出上限の更新、送り終えた相手への通知を送出します。問い合わせを受けた場合は、その時点の状態と送出上限を 1 回返します。送出上限を使わない受信側は、最初に送出できる時点で「上限なし」を 1 回送り、問い合わせにも「上限なし」を返します。問い合わせを受けた時点で欠けている DATA があれば、続けて NACK を送出します。`unicast`、`multicast`、`broadcast` では、受信報告に、その時点の送出上限を載せます。通信記録を使う場合は、周期処理で、通信記録を理由とする要求と解除を送出し、書き出しの停滞を確かめます。 |
| 受信側の通知スレッド | コールバックからの復帰時に占有量から減算します。解除のしきい値を下回ったら、その場で解除 (新しい送出上限を載せる) を送出します。通信記録の理由が残っている場合は、通信記録だけを理由とする要求を送出します。 |
| 送信側の受信スレッド | 抑制の要求と解除を受理したときだけ、要求の期限と理由、および送出上限を更新し、送信スレッドへ通知します。上限なしを受けた場合は、その相手に送出上限がないものとして扱い、有効な要求は取り消しません。`multicast` と `broadcast` 以外の UDP では、相手がいない状態で相手からパケットを受けると、その通番から初期の幅に戻し、問い合わせを 1 回送出します。再送を行う UDP では、範囲の通知を受けるたびに、確かめた番号を進め、未達かどうかを判定します。 |
| 送信側の送信スレッド | 相手が「止める状態」の間、送信キューから取り出した DATA の送出を待ちます。解除、期限の経過、送出上限の更新または破棄、close の開始で再開します。UDP では、送出上限または初期の幅で止まっている間、問い合わせを送出します。最初の問い合わせは止まり始めてから 10 ms 後で、以後は間隔を 2 倍にし、`flow_control_request_interval` を上限とします。`multicast` と `broadcast` では、止めている受信者だけを問い合わせに載せます。`unicast`、`unicast_bidir`、`unicast_bidir_n1` では、確かめていない DATA があるのに範囲の通知が届かない場合にも、問い合わせを送出します ([送信中の確認](protocol.md#送信中の確認-1-対-1-の通信種別))。通信記録を使う場合は、自局の記録による抑制の間も送出を待ち、10 ms 以内の間隔で、解除と書き出しの停滞を確かめ直します。 |

- 解除は、占有量の減算を行った通知スレッドが送出します。受信スレッドの周期処理を待つと、送信側の再開が再送周期の分だけ遅れるためです。パケットの封緘と送出は、送信スレッド、受信スレッド、ヘルス チェック スレッドも並行して行っており、送出通番はアトミックに採番します。
- 受信側は、占有量と要求の状態の遷移、およびフロー制御パケットの送出を、1 つの排他の下で一組として行います。受信スレッドの要求と通知スレッドの解除が、状態の遷移と異なる順序で送出されることを防ぐためです。N:1 モードでは、ピアの宛先を参照するため、`peers_mutex`、フロー制御の排他の順に取得します。
- 送信側は、受信スレッドが書き込んだ送出上限と受けた時刻を、送信スレッドがアトミックに読みます。受けた時刻を先に書き、送出上限を後に書くことで、送出上限を読んだ送信スレッドは対応する時刻を読めます。次に割り当てる通番は、送信ウィンドウの排他の下で読みます。
- 送信スレッドのまとめ送り (TCP と UDP) は、送出上限までに送出できる数を超えて外側パケットを組み立てません。送出上限の判定はまとめ送りの前に 1 回だけ行うためです。`unicast_bidir_n1` のサーバーは、ピアごとの送出上限までに送出できる数で、そのピア宛てのまとめる数を抑えます。
- OS の受信バッファーの大きさは、サービスを開くときに、受信に使う全経路のソケットから 1 回だけ取得します。`unicast_bidir_n1` のサーバーは、送出上限を計算するたびに、その時点の送信中のピアの数で受信バッファーの幅を割ります。送信中のピアは、直近の `flow_control_request_interval` の間に DATA を受信したピアと、問い合わせを送ってきたピアです。
- `multicast` と `broadcast` の送信者は、送出できる数の計算と、問い合わせに載せる受信者の取り出しを、受信者の管理表と同じ `callback_mutex` の下で行います。次に割り当てる通番は、`callback_mutex` を取得する前に送信ウィンドウの排他の下で読みます。2 つの排他を重ねて保持しないためです。
- 容量超過で切断した相手は、占有量が解除のしきい値を下回るまで採用しません。採用すると、次の DATA で再び容量を超え、接続と切断の通知が繰り返されるためです。
- N:1 モードの送信スレッドは、抑制中のピア宛のエントリを送信キューから取り出して保留し、ほかのピア宛を先に送出します。保留したエントリは、完了待ちの番号だけを先に進め、送信キューの容量は送出するまで占有し続けます。close は、保留がなくなるまで送信キューの排出を待ちます。
- 抑制中のピア宛の新しい送信要求は受け付けません。保留が送信キューを占有して、ほかのピア宛の送信を止めないようにするためです。

### 通信記録による抑制

通信記録を使うサービスは、未出力の記録の量に基づいて、自局の新しい DATA の送出を止め、要求を送れる相手には抑制を要求します。  
記録の書き出しは、通信スレッドとは別のトレースのスレッドが行います。

- 相手への要求と解除は、受信スレッドだけが送出します。トレースのスレッドは、使用率に応じて抑制の状態を切り替えるだけで、フロー制御の排他を取得せず、相手へパケットを送りません。フロー制御の排他は、書き込みが詰まった通信スレッドが保持していることがあり、待つと書き出しも止まるためです。
- 送信スレッドは、記録による抑制で止まっている間も、相手の判定を毎回行います。`multicast` と `broadcast` の送信者は、前回の判定からの経過時間を、前回の判定で送出を止めていた受信者へ加算するためです。判定を飛ばすと、自局の記録のために止めた時間が受信者の時間として加算され、受信者を誤って除外します。
- 書き出しが 1 秒間進まない停滞は、通信スレッドと送信 API が検出します。抑制中に限り、受信スレッドの周期処理、送信スレッドの待ち、送信 API の判定、記録の受け付けのそれぞれで確かめます。トレースのスレッドがファイルへの書き込みの中で止まっていても、抑制を解除するためです。
- 送出上限を使わない `multicast` と `broadcast` の受信者は、フロー制御の資源を持ちません。このため、トレースのスレッドが、記録を始める前に要求用の資源を確保し、受信スレッドが、記録の受付が始まった後の周期処理で受け取って使い始めます。受付が止まったら、受信スレッドが、要求中であれば解除を送出してから資源を解放します。資源を確保できない場合は、記録を始めません。この資源を参照するのは受信スレッドだけです。

### フロー制御を使わない場合の速い経路

フロー制御を使わない構成では、フロー制御のための時刻の取得とロックの取得を、送信と受信のたびには行いません。  
相手がフロー制御パケットを 1 個も送らない場合に、フロー制御を追加する前と同じ処理量で送受信するためです。

Table: フロー制御を使わない場合に判定を省く条件

| 経路 | 判定を省く条件 | 条件の更新 |
|---|---|---|
| 受信側 | 容量が 0 で、OS の受信バッファーに基づく送出上限も使わず、フロー制御の資源を生成していない | サービスを開くときに決まり、以後は変わりません。ただし、送出上限を使わない `multicast` と `broadcast` の受信者は、通信記録を受け付けている間だけ、要求用の資源を持ちます。容量が 0 の受信側は、資源を生成した場合も、占有量の加算と減算を行いません。 |
| 送信側 (片方向 UDP) | 受信者の管理表に要求か送出上限が残っている可能性がない | 受信スレッドがフロー制御パケットを受理したときに立て、送信スレッドが管理表を走査して要求と送出上限が残っていないときに下ろします。 |
| 送信側 (双方向 UDP の 1:1 と TCP) | 要求がなく、相手から「上限なし」を受けているか、相手がいないものとして送出上限を破棄している | 受信スレッドがフロー制御パケットを受けたときに書き込みます。要求は、期限の経過、セッションの変更、相手の切断の判定、TCP の再接続で要求なしへ戻します。送出上限は、セッションの変更と TCP の再接続で未通知へ、相手の切断の判定と期限の経過で「相手がいない」状態へ戻します。 |
| 送信側 (N:1 モード) | 要求または送出上限を保持しているピアの数が 0 で、送信スレッドが保留しているエントリもない | ピアの数は `peers_mutex` の下で増減します。フロー制御パケットを受けたピアを 1 回だけ数え、要求の期限の経過、送出上限の破棄、相手の切断、セッションの変更で要求と送出上限がどちらもなくなったピアと、解放したピアを外します。 |

- 送信側は、上の条件に加えて、通信記録による抑制中でないことを、アトミックの読み取りだけで確かめます。通信記録を使わないサービスでは、読み取りも行いません。
- 判定を省く条件は、アトミックの読み取りだけで確かめます。条件が成り立たない場合は、ピアごと、または相手ごとに判定します。
- ピアの数は、抑制が必要なピアを必ず含みます。数を減らし忘れた場合は判定を省けなくなるだけで、動作は変わりません。
- 判定の直後に届いたフロー制御パケットは、次の判定から反映します。判定を省かない場合も、判定と送出の間に同じ時間差があります。
- 待ち合わせを指定した N:1 モードの送信は、送信スレッドが保留しているエントリの総数が 0 なら、完了待ちの後の保留の確認を省きます。送信スレッドは、完了待ちの番号を進める前に総数へ加えるため、完了待ちの後に 0 であれば、そのピア宛の保留もありません。
- 待ち合わせを指定しない送信で、メッセージの断片が 1 つの場合は、空きの確認と登録を送信キューの 1 回の排他で行います。

## 送信の速さの制限

設定と、上限の式の意味は [設定ファイル仕様](config.md#送信の速さの制限) を参照してください。

サービスごとに 1 つの残量を、コンテキスト (`send_limiter`) が持ちます。残量は、設定した速度で増え、`send_burst_size` で止まり、ソケットへ渡せた長さだけ減ります。  
上限を設定しないサービスと、DATA を送らない役割では残量を作りません。送信のたびに残量の有無を確かめるだけで、時刻の取得とロックの取得を増やしません。

### 待つ送信と待たない送信

Table: 送信の種類ごとの残量の扱い

| 送るもの | 送るスレッド | 残量が足りない場合 |
|---|---|---|
| 新しい DATA、再送する DATA | 送信スレッド | 足りるまで待つ |
| 制御パケット (PING、NACK、REJECT、FIN、フロー制御、受信報告、鍵の確立など) | 各スレッド | 待たずに送る。残量は負になり、その分だけ後の DATA が遅れる |

- 差し引く処理は、ソケットへ渡す関数 (`infra/potr_socket_io.c`) に置きます。送る箇所ごとに差し引くと、送る箇所を増やしたときに数え漏れるためです。接続を公開する前の TCP の経路へ書き込む鍵の確立だけは、書き込みの後に差し引く関数を呼びます。
- 残量を待つのは送信スレッドだけです。待つ間は、ほかのスレッドが使うロックを保持しません。
- 差し引きは、ソケットへ渡した後に行います。渡す前に差し引くと、渡すまでの間にも残量が増え、実際に送った時刻から見て上限の式を超えることがあるためです。

### 送信スレッドが待つ場所

送信スレッドは、新しい DATA を、次の順に確かめてから送ります。

1. 渡された再送があれば、先に送る。
2. フロー制御と通信記録による抑制が解けるまで待つ。
3. 外側パケットを組み立てる前に、1 個目を送る残量がたまるまで待つ。待った後は 1 に戻る。
4. 残量に収まる数の外側パケットを組み立てる。
5. 送信ウィンドウのロックの下で、再送が渡されていないことと、残量が足りることを確かめ直す。足りなければ、登録せずにロックを放して待つ。
6. 送信ウィンドウに登録し、封緘して送る。送信時刻と送出番号は、封緘のときに付ける。

- 3 の必要な量は、後続のメッセージを詰めた後の長さと、送る経路の数の積で求めます。先頭の 1 件だけで求めると、上限に達している間、メッセージごとに小さいパケットに分かれるためです。
- 5 で確かめ直すのは、組み立てる間に、送る経路が増えることがあるためです。
- 待ちは、再送の受け渡し、相手の切断、フロー制御の変化、送信キューの中断で終わります。送れる経路がない場合は、残量が負でも待たず、送信の失敗とします。
- `unicast_bidir_n1` のサーバーで、待つ間に宛先のピアが「止める状態」になった場合は、そのピア宛のエントリだけを保留し、ほかのピア宛を先に送ります。組み立てる前に待つのは、この保留のためでもあります。
- 渡された再送と、TCP で優先グループを切り替えた後の送り直しは、1 個ずつ残量を待ちます。切り替えの送り直しで待つ間に接続が替わった場合は、保持している最も古い DATA から送り直します。

### 送信に関わるロックの取得順

Table: 送信に関わるロックの取得順

| 順 | ロック | 保護するもの |
|---|---|---|
| 1 | `peers_mutex` (N:1 モードだけ) | ピアの表 |
| 2 | `send_window_mutex` | 送信ウィンドウ、再送の印、再送と REJECT の記録、次に割り当てる通番 |
| 3 | `udp_send_mutex[i]`、`tcp_send_mutex[i]` | ソケットへの書き込み |
| 4 | `callback_mutex` | 経路の選択の状態、通知 |
| 5 | 残量のロック、送信キューのロックなど、末端のロック | 残量、送信キュー |

順 5 のロックは、保持したままほかのロックを取得しません。どのロックを保持していても取得できます。  
TCP の送信の完了の記録では、`send_window_mutex` を保持したまま送信キューのロックを取得します。  
TCP と受信処理のロックを含む全体の順は、`potr_context.h` の `tcp_recv_mutex` の説明で定めます。

### 閉じる順序

UDP のサービスを閉じる処理は、次の順に進みます。上限を設定しない場合も同じです。

1. 送信キューの残りと、渡された再送を送り終えるのを待つ。上限を設定している場合は、残量の範囲で送る。
2. 再送を行う通信種別では、相手が最後まで受け取ったことを確かめる ([閉じる処理の確認](protocol.md#閉じる処理の確認))。この間も、再送の求めに応じる。
3. ヘルス チェック スレッドを止める。
4. FIN を送る。
5. 受信スレッド、送信スレッドの順に止める。

双方向の通信種別の相手は、DATA の受信を生存の確認に使いません。送り終え、受け取りを確かめる前に PING を止めると、相手が切断と判定し、残りの DATA が失われるため、この順とします。

再送を行う通信種別では、1 と 2 を、`close_timeout` から決めた 1 つの期限で打ち切ります。期限を過ぎると、送信キューを中断して残りを破棄します。RAW モードは、期限を使わずに残りを送り切ります。

TCP は、DATA の受信を生存の確認に使い、FIN_ACK で受け取りを確かめるため、ヘルス チェック スレッドを先に止めます。期限には、同じ `close_timeout` を使います。残量を待つ時間も期限に含み、期限に達した場合は、送信キューの中断によって待ちを打ち切ります。

## 優先グループによる送信先の切り替え

各経路には `path_group1` 〜 `path_group8` によって優先グループ番号 (1〜4、`POTR_MAX_PATH_GROUP = 4`) を割り当てます。番号が小さいほど優先度が高く、送信者は DATA と再送パケットの送信先として到達可能な最上位グループを選択します。

- グループ内に到達可能な経路が 1 つ以上あれば、そのグループは到達可能です (一対多では報告中の全受信者について 1 つ以上届く経路がある場合に到達可能とみなします)。
- 選択中のグループが到達不能になった場合は、到達可能な最上位グループへ切り替えます。TCP では切り替え前の欠番を防ぐため、保持している直近 `window_size` 個の送信済み DATA を通番順に新グループへ送り直します。
- より上位のグループが回復した後は、`group_failback` (0 の場合は実効 `health_timeout`) の間だけ上位グループと選択中グループの両方へ二重送信し、安定して到達可能であれば上位グループのみへ切り戻します。
- RAW モード、ヘルス チェック無効、または片方向で受信報告を 1 件も受け取っていない状態 (起動後 `health_timeout` 経過後を含む) では、全グループの全経路へ送信します。
- PING、FIN、FIN_ACK、ハンドシェイク、鍵配布は待機グループの監視や制御のため常に全グループの全経路へ送出します。

## 証明書方式 (auth = "cert") の認証と鍵確立

証明書方式では、OS 差異のない OpenSSL を porter が直接呼び出して X.509 証明書の検証とハンドシェイクを行います。OpenSSL を呼び出す処理は porter 内部の 1 つのモジュールに集約し、内部ヘッダーには OpenSSL の型を出しません。

- UDP の全通信種別では DTLS 1.2、TCP (`tcp`、`tcp_bidir`) では TLS 1.3 を使用し、OpenSSL のメモリ BIO を使って生成したバイト列を `POTR_FLAG_HANDSHAKE` パケットのペイロードとして送受信します。
- 暗号の組は ECDHE と AES-256-GCM に限定して前方秘匿性を確保し、両端が互いの証明書を検証します (`ca_file` + `peer_names` + 任意 `crl_file`、または `pinned_certs`)。`unicast_raw_group` でメンバーに `cert_name` がある場合は、どちらの検証を満たしたときも証明書の名前を照合し、一致しなければ拒否します。
- ハンドシェイク完了後、RFC 5705 (DTLS 1.2) / RFC 8446 7.5 節 (TLS 1.3) の鍵導出機能 (ラベル `EXPORTER-porter-v2`、文脈に両端のセッション識別子) で 64 バイトを導出し、方向ごとの 32 バイトの鍵に分割します。以後のデータ保護には cplat の AES-256-GCM API を使用します。
- 一対多 (`multicast`、`broadcast`) では、受信者が送信者のユニキャスト アドレスとポートへハンドシェイクを行い、送信者はセッションごとに生成した 32 バイトのグループ鍵を受信者用の鍵で暗号化して `POTR_FLAG_KEY` で配布します。受信者は、受け取った鍵の番号を `POTR_FLAG_KEY_ACK` で返します。
- 一対多の送信者は、グループ鍵を替えるスレッドを 1 本起動します。このスレッドは、周期の判定、失効リストの読み直し、受信者の証明書の再検証、鍵の配布と送り直し、期限による切り替えを行います。ファイルの読み取りは通信のロックの外で行い、証明書の再検証は受信者 1 人ごとにロックを取り直すため、送信を止め続けません。手順は [グループ鍵の番号と切り替え](protocol.md#グループ鍵の番号と切り替え) を参照してください。

```mermaid
sequenceDiagram
    autonumber
    participant S as 送信者<br>(multicast / broadcast)
    participant R as 受信者<br>(cert 方式)

    Note over S,R: 1:1 / TCP では最初に完了した経路の鍵を全経路で共有

    R->>S: POTR_FLAG_HANDSHAKE (クライアント Hello)
    S->>R: POTR_FLAG_HANDSHAKE (サーバー Hello・証明書)
    R->>S: POTR_FLAG_HANDSHAKE (証明書・検証完了)
    S->>R: POTR_FLAG_HANDSHAKE (ハンドシェイク完了)

    Note over S,R: EXPORTER-porter-v2 から方向別の鍵を導出

    opt 一対多 (multicast / broadcast)
        S->>R: POTR_FLAG_KEY (受信者用の鍵でグループ鍵を暗号化して配布)
        R->>S: POTR_FLAG_KEY_ACK (受け取った鍵の番号)
    end

    S->>R: POTR_FLAG_DATA / POTR_FLAG_PING (グループ鍵または送信方向鍵で保護)
    R->>S: POTR_FLAG_REPORT / POTR_FLAG_NACK (受信者ごとの鍵または受信方向鍵で保護)
```

Figure: 証明書方式のハンドシェイクと鍵確立の流れ

## 型定数

### potr_type

```c
typedef enum {
    POTR_TYPE_UNICAST_RAW     = 1,  /* UDP 再送制御無し */
    POTR_TYPE_MULTICAST_RAW   = 2,
    POTR_TYPE_BROADCAST_RAW   = 3,
    POTR_TYPE_UNICAST         = 4,  /* UDP 再送制御あり */
    POTR_TYPE_MULTICAST       = 5,
    POTR_TYPE_BROADCAST       = 6,
    POTR_TYPE_UNICAST_BIDIR   = 7,  /* UDP 双方向 */
    POTR_TYPE_UNICAST_BIDIR_N1 = 8, /* UDP 双方向 N:1 */
    POTR_TYPE_TCP             = 9,  /* TCP */
    POTR_TYPE_TCP_BIDIR       = 10, /* TCP 双方向 */
    POTR_TYPE_UNICAST_RAW_GROUP = 11, /* 送受信のポートを共用する UDP 再送制御無し (GROUP) */
} potr_type;
```

### unicast_bidir における RECEIVER の追加フィールド

`POTR_TYPE_UNICAST_BIDIR` の `POTR_ROLE_RECEIVER` は、通常の RECEIVER が持たない以下のフィールドを追加で保持します。

```c
potr_internal_send_queue        send_queue;    /* 送信キュー */
potr_internal_window send_window;   /* 送信ウィンドウ */
cplat_thread     *send_thread;   /* 送信スレッド */
cplat_thread     *health_thread; /* ヘルス チェック スレッド */
cplat_local_lock *health_mutex;
cplat_condvar    *health_wakeup;
```

### コールバック要件

`POTR_TYPE_UNICAST_BIDIR` では両端ともコールバックが必須です。`member_id` は 0、`bind_addrs` は `NULL`、`bind_addr_count` は 0 です。閉塞に対応しない種別のため、`blocks` は `NULL`、`block_count` は 0 です。

```c
/* SENDER 側 (設定ファイル使用) */
potr_service_open_from_config("porter-services.jsonc", 4020, POTR_ROLE_SENDER, 0, NULL, 0, NULL, 0, on_recv,
                              &handle);

/* RECEIVER 側 (設定ファイル使用) */
potr_service_open_from_config("porter-services.jsonc", 4020, POTR_ROLE_RECEIVER, 0, NULL, 0, NULL, 0, on_recv,
                              &handle);
```

## 通信種別の比較

Table: 通信種別ごとの特性比較

| 項目 | unicast | tcp | tcp_bidir | unicast_bidir | unicast_raw_group |
|---|---|---|---|---|---|
| トランスポート | UDP | TCP | TCP | UDP | UDP |
| データ方向 | 一方向 | 一方向 | 双方向 | 双方向 | 全局が送受信 (相手ごとに独立した一方向) |
| 接続確立 | なし | TCP 3way | TCP 3way | なし | なし |
| NACK / 再送 | ○ (RECEIVER → SENDER) | × | × | ○ (双方向) | × |
| スライディング ウィンドウ | ○ | × | × | ○ (両端) | 受信の順序整列だけ (相手ごと) |
| PING の送信 | SENDER | 両端 | 両端 | 両端 | 全局が相手ごとに送信 |
| ヘルス チェック タイムアウト | RECEIVER 監視 | 両端監視 | 両端監視 | 両端監視 | 全局が相手ごとに監視 |
| 監視方法 | `last_recv_ts` | PING の最終受信時刻 | PING の最終受信時刻 | `last_recv_ts` | `last_recv_ts` (相手ごと) |
| src_port | 省略可 (証明書方式の SENDER は必須) | 省略可 (SENDER の bind、RECEIVER の接続元の照合) | 省略可 (SENDER の bind、RECEIVER の接続元の照合) | 1:1 は省略可、N:1 では送信元ポート フィルターとして任意 | 指定不可 (`port` を使う) |
| 自動再接続 | なし | ○ (SENDER) | ○ (SENDER) | なし | なし |
| マルチパス | ○ (最大 8 経路) | ○ (最大 8 経路) | ○ (最大 8 経路) | ○ (最大 8 経路) | ○ (最大 8 経路。優先グループなし) |
| コールバック | RECEIVER 必須 (SENDER は指定不可) | RECEIVER 必須 (SENDER は指定不可) | 両端必須 | 両端必須 (N:1 は `peer_id` 付き) | 全局必須 (`peer_id` 付き) |

---

## UDP / TCP 機能共有状況

各機能ブロックが UDP・TCP のどれで使われるかを示します。

Table: UDP と TCP における機能ブロックの共有状況

| 機能ブロック | UDP | TCP | 備考 |
|---|---|---|---|
| `flush_packed()` | ✅ | ✅ | `is_tcp_type()` の判定で送信部分を分岐。TCP は選択中のグループのアクティブ path にループ送信 |
| `health_thread_func()` | ✅ | ✅ | `is_tcp_type()` で分岐済み |
| `thread_recv_slot_deliver_payload_elem()` | ✅ | ✅ | 完全共有 |
| `potr_internal_packet_parse()` | ✅ | ✅ | 完全共有 |
| `potr_internal_window_recv_push/pop()` | ✅ | ✅ | TCP では複数 path からの重複排除に使用。`recv_window_mutex` で保護 |
| `potr_internal_window_send_push()` | ✅ | ❌ | NACK 再送バッファー用。TCP は不要 (TCP がトランスポート保証) |
| `recv_thread_func()` | ✅ | ❌ | UDP 専用 (`select` + `recvfrom`) |
| `tcp_recv_thread_func()` | ❌ | ✅ | TCP 専用。path 数分起動 |
| `sender_connect_loop()` | ❌ | ✅ | TCP SENDER 専用 |
| `receiver_accept_loop()` | ❌ | ✅ | TCP RECEIVER 専用 |

### window の使用目的の違い

Table: UDP と TCP におけるウィンドウ利用目的の比較

| 目的 | UDP | TCP |
|---|---|---|
| 重複排除 | ✅ | ✅ (複数 path からの重複排除) |
| 順序整列 | ✅ | ✅ |
| NACK 再送 | ✅ | ❌ |
| `potr_internal_window_send_push()` | ✅ | ❌ |

TCP は各接続でトランスポート層が再送を保証するため `potr_internal_window_send_push()` は不要。  
`potr_internal_window_recv_push/pop()` は複数 path からの重複排除・順序整列のみを目的として使用します。

---

## TCP 処理フロー

### TCP 送信フロー

```
potr_service_send()
  -> フラグメント化 -> send_queue.push()
    -> send_thread_func() -> flush_packed()
        +- UDP: potr_internal_udp_sendto() -> cplat_socket_watch_sendto() (全 path)
        +- TCP: tcp_write_all_paths() -> potr_internal_tcp_send_all() (全 path、送信前に potr_internal_tcp_check_writable() でブロック回避)
```

### TCP 受信フロー

```
tcp_recv_thread_func(path_idx)
  -> cplat_socket_watch_wait_readable_multi(watch, cancel)
  -> potr_internal_tcp_frame_reader_step(tcp_recv_buf[path_idx])
  -> [tcp_recv_mutex lock]
  -> tcp_handle_packet()
     -> パケット解析、認証、受信専用領域への復号
     -> [recv_window_mutex lock]
     -> セッション照合、ウィンドウへの投入と順序整列
     -> パケット取り出し
     -> [recv_window_mutex unlock]
     -> フラグメント結合、受信専用領域への展開
     -> callback(POTR_EVENT_DATA)
     -> 後続の取り出しと配信、保留 FIN の処理
  -> [tcp_recv_mutex unlock]
```

ソケットの読み取り先は経路別に確保し、解析から DATA 配信完了までは `tcp_recv_mutex` で直列化します。  
読み取りとポーリングはこのロックの外で行うため、片方の経路が受信待ちでも別経路の処理を継続できます。  
ウィンドウから取り出したペイロード、フラグメント結合領域、展開済み領域は、コールバックが復帰するまで別の受信スレッドから変更されません。

暗号化・圧縮と復号・展開の作業領域は送受信で分離します。  
これにより、双方向通信の送信処理やコールバックからの圧縮返信が受信データを書き換えることを防ぎます。  
受信専用領域と経路別バッファーはサービス開始時に確保し、受信スレッドの終了後に消去して解放します。

---

## スレッド起動タイミング

Table: UDP と TCP のスレッド起動タイミング比較

| スレッド | UDP | TCP |
|---|---|---|
| connect / accept | なし | `potr_service_open()` 時に path 数分 |
| recv | `potr_service_open()` 時に 1 本 | path 接続ごとに 1 本 (`start_connected_threads()` 内) |
| send | `potr_service_open()` 時に 1 本 | 最初の path 接続後 (全 path 共有 1 本) |
| health | `potr_service_open()` 時に 1 本 | path 接続ごとに 1 本 (`start_connected_threads()` 内) |
| トレース (トレース設定ファイルのパスがある場合) | `potr_service_open()` 時に、通信スレッドより前に 1 本 | `potr_service_open()` 時に、connect / accept より前に 1 本 |

UDP は `potr_service_open.c` が直接全スレッドを起動します。  
TCP は ConnectThread が接続確立後に `start_connected_threads()` (`potr_connect_thread.c`) を呼び出して recv/send/health の各スレッドを起動します。

---

## n_path 決定ロジック

`potr_service_open.c` にて `dst_addr[i]` の非空エントリを先頭から順に確認し、最初の空エントリで探索を終了します (最大 `POTR_MAX_PATH`)。  
N:1 モード (`max_peers > 1`) では `n_path = 1` に固定。

---

## CONNECTED / DISCONNECTED イベント管理

Table: UDP と TCP の接続イベント発火条件比較

| | UDP | TCP |
|---|---|---|
| `POTR_EVENT_CONNECTED` 発火条件 | 初受信時 (recv スレッド) | アクティブ path 数が 0 → 1 になった時 (connect スレッド) |
| `POTR_EVENT_DISCONNECTED` 発火条件 | health timeout | アクティブ path 数が 1 → 0 になった時 (recv / health スレッド) |
| 状態管理 | `health_alive` フラグ | `tcp_active_paths` カウンター (`tcp_state_mutex` 保護) |

---

## RECEIVER 接続元フィルター・セッション識別 (TCP)

`receiver_accept_loop()` にて `accept()` 直後に以下の 2 段階検証を行います。

**① 接続元アドレス フィルター**

- RECEIVER が listen するアドレス: `dst_addr[i]` (SENDER から見た接続先)
- `src_addr[i]`: listen アドレスではなく、accept 後の **接続元 IP フィルター**
- `src_port`: accept 後の **接続元ポート フィルター**

不一致の場合は即座に `close()` して破棄し、次の `accept()` に戻ります。

**② セッション識別 (先読みパケットによる UDP との対称化)**

アドレス フィルター通過後、`thread_connect_read_first_packet()` で最初のアプリケーション パケットをタイムアウト付きで受信し、パケット内のセッション識別子 (`session_tv_sec`, `session_tv_nsec`, `session_id`) を取得します。`session_establish_mutex` を取得した上で `thread_connect_session_compare()` を呼び、新旧を分類して処理します。

Table: TCP セッション識別結果の分類と処置

| 分類 | 意味 | 処置 |
|---|---|---|
| `TCP_SESSION_NEW` | 新セッション (または初回接続) | 全アクティブ パスを切断し `reset_connection_state()` を呼び出します。その後 recv スレッドを起動します。 |
| `TCP_SESSION_SAME` | 既存セッションの追加パス | `reset_connection_state()` は呼び出さずに recv スレッドを起動します。 |
| `TCP_SESSION_OLD` | 期限切れセッション | `close()` して破棄し、次の `accept()` に戻ります。 |

先読みしたパケットは `tcp_first_pkt_buf[path_idx]` に格納され、recv スレッドがループ開始時に優先的に処理します。これにより、UDP の `recvfrom()` が原子的に行うデータ受信・送信元識別・セッション識別を、TCP でもセッション層レベルで対称に実現します。

## サービス資源の所有権と解放条件

コンテキストは共通バッファー、ウィンドウ、残存ソケット、ピアテーブル、鍵とコールバック用ロックを所有し、使用する全スレッドの終了待ち後に共通処理で解放します。  
N:1 のコンテキスト側ウィンドウとピア側ウィンドウは、別々に確保した資源として回収します。  
通信の終了手順とスレッド停止は解放の呼び出し側が担い、共通解放処理は FIN 送信、キュー排出やスレッド停止を実行しません。

Table: サービス資源の所有者と使用終了条件

| 資源 | 所有者と解放条件 |
| --- | --- |
| 共通バッファー、コンテキストのウィンドウ、鍵、コールバック用ロック | コンテキストが所有し、全利用スレッドの終了待ち後に `api_context_dispose_resources` が回収 |
| 残存ソケット | 停止処理が必要な shutdown・close を行い、停止後に残る有効ソケットを共通解放で回収 |
| N:1 ピア資源 | ピアテーブルが管理し、全利用スレッドの終了待ち後に共通解放からテーブル破棄へ委譲 |
| TCP サービス用同期資源と TCP health の同期資源 | サービスが所有し、接続管理と従属スレッドの終了待ち後に `api_context_dispose_tcp_sync` が回収 |
| UDP の送信用ロック、解除オブジェクト、health の同期資源 | サービスを開く処理がスレッドの起動前に生成し、全利用スレッドの終了待ち後に共通解放で回収 |
| コンテキストの送信ウィンドウのロック (`send_window_mutex`) | サービスを開く処理が、全種別で、送信ウィンドウと合わせてスレッドの起動前に生成し、全利用スレッドの終了待ち後に共通解放で回収。スレッドの起動と停止では、生成も破棄も行わない |
| 送信キュー | 初期化成功後はサービスが所有し、利用スレッドの停止後に開始失敗側か通常終了側が回収 |
| 送信の速さの制限の残量 (`send_limiter`) | サービスを開く処理が、送信スレッドと受信スレッドの起動前に満杯で生成し、全利用スレッドの終了待ち後に共通解放で回収。TCP の再接続では戻さない |
| トレースのスレッドと、未出力の記録の領域 | `trace_recorder` が所有する。サービスを閉じる処理が、通信スレッドの停止の後にスレッドの終了を待って解放する。終了しない場合は所有をスレッドへ渡し、スレッドが終了時に解放する |
| TCP 受信者用先読みバッファーとセッション確立ロック | connect の start が生成し、準備失敗時か全 connect スレッドの終了待ち後に回収 |

`running` フラグは停止要求と稼働状態を表し、生成済みハンドルの所有権とは区別します。  
スレッドが自然終了してフラグが 0 になっても、所有するハンドルの終了待ちを省略しません。  
終了待ちの後はハンドルを NULL、解放後のポインターは NULL、クローズ後のソケットは INVALID へ戻します。  
終了待ちは失敗しないため、スレッドの停止関数が戻った時点で、そのスレッドが使う資源を解放できます。

開始失敗時と通常終了時のどちらでも、平文を保持しうる共通バッファーとコンテキスト内の鍵を解放前に消去します。  
TCP の先読みバッファーも、使用スレッドの終了待ち後に消去して回収します。
