<!--
生成元: agree-before-implement スキルを参考に作成
文書種別: アドバイザリ (advisory)
最終更新日時: 2026-12-19 09:39:37 JST
最終更新エージェント: claude code (Fable サブエージェント)
稼働 OS: Linux (WSL)
上流文書: porter のサービス再編成に関するユーザー指示
下流文書: 261218-porter-service-reorganization-backlog.md (未作成・削除の場合あり)
再開手順: agree-before-implement の SKILL.md を環境内で探索して読み込み、BL-001 を起点に新規案件として検討してください。対策元の残課題一覧を保持し、継続作業の進捗を記録してください。
-->

# 261218 porter のサービス再編成 アドバイザリ

## 再編成の目的と決定事項

同じサービスに加入した参加者が、1 つのサービス定義と各自のハンドルで相互に送受信できるようにします。UDP GROUP では全参加者が共通のポート番号を使います。相手や送信方向ごとにサービスを開く必要がなくなり、各ホストで使用するポート、ソケット、スレッドを減らすことが目標です。

サービスは片方向 7 種と双方向 7 種の計 14 種です。双方向はすべて `_group` を接尾辞とし、全参加者が MEMBER として送受信します。すべての GROUP で全員送信ができます。UDP ユニキャストと TCP では、参加者を 1 人指定する個別送信もできます。

Table: 再編成後のサービス設定で指定する通信種別

| 配送方式 | 片方向 (SENDER / RECEIVER) | 双方向 (MEMBER) |
|---|---|---|
| UDP ユニキャスト、RAW | `unicast_raw` | `unicast_raw_group` |
| UDP マルチキャスト、RAW | `multicast_raw` | `multicast_raw_group` |
| UDP ブロードキャスト、RAW | `broadcast_raw` | `broadcast_raw_group` |
| UDP ユニキャスト、通常 | `unicast` | `unicast_group` |
| UDP マルチキャスト、通常 | `multicast` | `multicast_group` |
| UDP ブロードキャスト、通常 | `broadcast` | `broadcast_group` |
| TCP | `tcp` | `tcp_group` |

**`POTR_TYPE_UNICAST_BIDIR` (7) と `POTR_TYPE_UNICAST_BIDIR_N1` (8) は廃止します。** 両者の用途を通常の `unicast_group` に統合します。既存アプリケーションのコード修正と再コンパイルを許容します。`tcp_bidir` (`POTR_TYPE_TCP_BIDIR`、10) を使うアプリケーションは `tcp_group` に移行し、送信先を明示します。両端で共通のメンバー定義を使い、それぞれ自局のメンバー ID を指定します。旧設定名と値 10 の扱いは設計時に定めます。

以下ではサービスの仕様と、実装上の制約や改修案を分けて示します。設定のキー名、列挙値の割り当て、API の引数とエラー コードの詳細は設計時に定めます。

### 現行の定義との差

2026-12-19 に現行の公開ヘッダーと照合した結果です。根拠のパスは `app/porter` からの相対パスで、`パス:行` の形で示します。行番号は porter のコミット `25ca0f8` のものです。

- 片方向 7 種は現行の値 1〜6 と 9 にそのまま対応します (`prod/include/porter/porter_type.h:90-102`)。
- 双方向 7 種の列挙子、`POTR_ROLE_MEMBER`、`POTR_TYPE_TCP_GROUP` は現行のソースにありません。本書と残課題一覧に出る名称はすべて案です。役割の列挙子は `POTR_ROLE_SENDER` (1) と `POTR_ROLE_RECEIVER` (2) だけで (`prod/include/porter/porter_type.h:115-116`)、`potr_service_open()` はこの 2 値以外を `POTR_ERR_INVALID_ARGUMENT` で拒否します (`prod/libsrc/porter/api/potr_service_open.c:528-533`)。
- 新設する双方向は 7 種です。残課題一覧の BL-009 にある「新規 11〜16」は 6 個なので、`tcp_group` が値 10 を引き継ぐ場合だけ足ります。値 10 を欠番にする場合は 11〜17 の 7 個が要ります。
- 設定の通信種別マスクは `1U << 種別値` の 32 ビット値です (`prod/include_internal/porter/protocol/config_schema.h:25`)。種別値が 31 以下であれば、マスクの型を変えずに追加できます。
- 設定ファイルのサービス項目に `port`、`members`、`addr1` はありません。現行のキーは `dst_port`、`src_port`、`dst_addr1`〜`dst_addr8`、`src_addr1`〜`src_addr8` などです (`prod/libsrc/porter/protocol/config_schema.c` のサービス項目表、`docs/config.md` の「services の各サービス」)。値の種類にオブジェクトはなく、入れ子は文字列の配列 (`pinned_certs`、`peer_names`) だけです (`prod/include_internal/porter/protocol/config_schema.h` の `POTR_CONFIG_VAL_*`)。`members` のような、ID をキーにしたオブジェクトの入れ子は、解析と検証の新しい機能になります。
- `potr_service_open()` と `potr_service_open_from_config()` の引数に、自局のメンバー ID を渡す場所がありません (`prod/include/porter/porter_spec.h`、`test/src/libporter/exportTest/exportTest.cc:17-22`)。`potr_service_def` にもメンバーの一覧を持つメンバーがありません (`prod/include/porter/porter_type.h:162-261`)。

## 参加者の役割と接続方法を分ける

`POTR_ROLE_SENDER` はアプリケーション データを送信し、`POTR_ROLE_RECEIVER` は受信します。`POTR_ROLE_MEMBER` は送受信の両方を行います。制御パケットの送受信は通信方式に従います。例えば、受信専用のアプリケーションでも、通常の UDP では porter が NACK を送信できます。

TCP GROUP では、各参加者が待ち受けと接続開始の両方を担えます。porter が相手ごとに接続方向を決めるため、利用者は CONNECT と LISTEN を指定しません。

現行の実装は、役割と通信種別の組み合わせで動作を切り替えています。MEMBER の追加は、次の分岐のすべてに影響します。

- 受信専用のサービスからの送信は `POTR_ERR_UNSUPPORTED` です。例外は `unicast_bidir`、`unicast_bidir_n1`、`tcp_bidir` の 3 種です (`prod/libsrc/porter/api/potr_service_send.c:501-506`)。
- コールバックは RECEIVER で必須です (`prod/libsrc/porter/api/potr_service_open.c:521-526`)。SENDER は `unicast_bidir` と `tcp_bidir` でだけ必須で、ほかの種別では指定すると失敗します (`prod/libsrc/porter/api/potr_service_open.c:158-180`)。このため、現行の片方向の送信役は、相手の接続や切断の通知を受け取れません。
- TCP では SENDER が接続を開始し、RECEIVER が待ち受けます (`prod/libsrc/porter/thread/potr_connect_thread.c:1139` 付近の分岐、`sender_connect_loop` は 495 行、`receiver_accept_loop` は 690 行)。待ち受けソケットを作るのは RECEIVER だけです (`prod/libsrc/porter/api/api_open_paths_tcp.c:50-86`)。
- 設定の検証は、役割を `POTR_CONFIG_ROLE_SENDER` (0x1) と `POTR_CONFIG_ROLE_RECEIVER` (0x2) のビットで受け取ります (`prod/include/porter/porter_type.h:468-472`、`prod/libsrc/porter/protocol/config_check.c:517-524`)。

## 全 GROUP で全員送信の指定を統一する

`potr_service_send()` の送信先に `POTR_PEER_ALL` を指定すると、自局を除く全員に送信します。個別送信では相手の `peer_id` を指定します。全員送信の対象と配送方法は通信方式によって異なります。

Table: GROUP の送信先指定と全員送信の動作

| 通信種別 | 個別送信 | 全員送信 (`POTR_PEER_ALL`) |
|---|---|---|
| `unicast_raw_group` | 可 | 自局を除く設定済みの全参加者に個別に送信 |
| `unicast_group` | 可 | 接続済みの参加者ごとに送信 |
| `multicast_raw_group`、`multicast_group` | 不可 | 共通のマルチキャスト アドレスに送信 |
| `broadcast_raw_group`、`broadcast_group` | 不可 | 対象ネットワークのブロードキャスト アドレスに送信 |
| `tcp_group` | 可 | 接続済みの参加者ごとに送信 |

現行の `POTR_PEER_NA` は 0、`POTR_PEER_ALL` は `UINT32_MAX` です (`prod/include/porter/porter_type.h:391-398`)。現行で `peer_id` を解釈するのは N:1 のサーバーだけです。それ以外の通信種別は `peer_id` を読まずに送信します (`prod/libsrc/porter/api/potr_service_send.c:729-730`)。マルチキャストとブロードキャストの GROUP で個別送信を拒否するには、送信先の検査を新設します。現行の片方向 7 種に同じ検査を入れるかどうかは未決です。入れると、現在は無視されている `peer_id` を渡している利用側が失敗するようになります。

### RAW ユニキャストは相手の生存状態にかかわらず送信する

`unicast_raw` と `unicast_raw_group` は、相手の起動や初回受信、接続確立を待たずに送信できます。porter はヘルス チェックを相手の生存監視と状態変化の通知に使います。相手が未検出または切断中でも、その状態を理由に送信を拒否しません。認証や暗号化を使う場合は、送信に必要な認証と鍵の確立が前提です。

どちらの通信種別でも、porter は送信データの到達確認や再送を行いません。送信 API が成功しても、相手への到達は保証されません。

`unicast_raw_group` の全員送信では、自局を除く設定済みの全参加者を対象とし、複数の経路を持つ相手も 1 人と数えます。例えば A、B、C を設定し、A だけが起動しているときも、A の送信対象は B と C です。

現行の `unicast_raw` の送信役は、この仕様と同じ動作です。送信 API が接続状態で送信を拒否するのは TCP と `unicast_bidir` だけで、片方向の UDP には接続状態の検査がありません (`prod/libsrc/porter/api/potr_service_send.c:524-548`)。証明書方式では、鍵を取得できるまで `POTR_ERR_DISCONNECTED` を返します (`prod/libsrc/porter/api/potr_service_send.c:507-519`)。RAW の送信は、指定によらずブロッキング送信になります (`prod/libsrc/porter/api/potr_service_send.c:550-554`)。

注意点が 2 つあります。

- 現行の `unicast_raw` の送信役はコールバックを登録できないため、「生存監視と状態変化の通知」を受けるのは受信役だけです。`unicast_raw` の送信役にも通知するかどうかは、仕様として決める必要があります。
- 現行の N:1 のサーバーは、PING を受けてからピアを登録し、接続済みのピアにだけ送信します。`unicast_raw_group` の「設定済みの全参加者に送信」は、設定からピアを先に登録する新しい経路になります。

### 通常の UDP ユニキャストと TCP は呼び出し時点で対象を確定する

`unicast_group` と `tcp_group` では、送信 API の呼び出し時点で接続済みの相手を列挙します。冗長経路があっても同じ参加者は 1 人と数えます。対象が 0 人なら `POTR_ERR_DISCONNECTED` を返します。処理中に接続した相手は今回の対象に加えず、後から接続した相手に過去のデータを送りません。

一部の相手への送信に失敗しても、残りの相手への送信を続けます。部分的に成功した場合の戻り値と失敗した相手の通知方法は詳細設計で定めます。全員に再送すると、すでに受け取った相手にも同じデータが届く可能性があります。

現行の N:1 のサーバーの全員送信が、この仕様の原型です。照合した結果は「N:1 のピア管理と全員送信には異なる流用条件がある」に示します。

### マルチキャストとブロードキャストは共通宛先に送信する

RAW、通常のどちらでも、送信側は受信者を列挙せず、受信者を検出していなくても共通宛先に送信できます。接続済みの相手が 0 人の場合のエラーは適用しません。送信の成功だけでは、受信者の有無や各参加者への到達は判定できません。

## TCP GROUP は全参加者をフルメッシュで直接結ぶ

`tcp_group` (`POTR_TYPE_TCP_GROUP`) の全参加者は `POTR_ROLE_MEMBER` です。参加者の各組に対して経路ごとに 1 本の TCP 接続を確立し、同じ接続で双方が送受信します。ほかの参加者による中継は不要です。

### 共通のメンバー定義から接続方向を決める

全参加者が同じサービス定義を読み、サービスを開くときに自局のメンバー ID を指定します。サービス内で一意の数値をメンバー ID とします。次の設定例では A、B、C の ID を順に 1、2、3 とします。

```json
{
    "services": {
        "1001": {
            "type": "tcp_group",
            "port": 12345,
            "members": {
                "1": { "addr1": "192.168.1.1" },
                "2": { "addr1": "192.168.1.2" },
                "3": { "addr1": "192.168.1.3" }
            }
        }
    }
}
```

全参加者が共通のポート番号で待ち受けます。各組でメンバー ID が小さい側が、OS が割り当てるエフェメラル ポートから大きい側の待ち受けポートへ接続します。ID は数値として比較するため、定義の記載順や起動順を変えても接続方向は変わりません。自局への接続は作りません。

Table: 1 経路で A、B、C がポート 12345 を共用する場合の接続

| 参加者 | 待ち受けポート | 接続を開始する相手 | 接続を受け付ける相手 |
|---|---|---|---|
| A (1) | 12345 | B、C | なし |
| B (2) | 12345 | C | A |
| C (3) | 12345 | なし | A、B |

### 接続中の相手全員への送信と個別送信を使い分ける

A が B、C と接続中に `POTR_PEER_ALL` を指定すると、A は B と C のそれぞれに直接送信します。C が停止していれば B だけが対象です。B、C の両方が停止していれば `POTR_ERR_DISCONNECTED` を返します。

B が C の `peer_id` を指定すると、C だけが B のデータを受け取ります。C は受信通知の `peer_id` で B に直接返信できます。A が停止しても B と C は通信を継続できます。宛先未指定の `POTR_PEER_NA`、未知または離脱済みの相手への送信は拒否します。接続と切断は参加者ごとに通知します。

現行の N:1 のサーバーは、`POTR_PEER_NA` に `POTR_ERR_INVALID_ARGUMENT`、存在しない `peer_id` に `POTR_ERR_NOT_FOUND`、未接続のピアに `POTR_ERR_DISCONNECTED` を返します (`prod/libsrc/porter/api/potr_service_send.c:625-631`、`701-723`)。GROUP でも同じ戻り値にそろえる案が自然です。

### 待ち受けと再接続を並行して進める

待ち受けスレッドは接続後の処理を別スレッドに引き渡し、次の接続を待ちます。接続開始側は相手が起動していない場合や接続が切れた場合に再試行します。B が再起動すると、A は B へ、B は C へ再接続します。A と C の接続は維持します。

参加者ごとにセッション、送信待ち、死活監視を管理し、接続ごとにソケットと受信途中のフレームを管理します。ある相手への接続待ちや送信待ちで、ほかの相手の通信を止めないようにします。サービス終了時は新規受付と再試行を停止し、接続処理を終了してから共有資源を解放します。

現行の待ち受けは、この仕様を満たしません。`receiver_accept_loop` は経路ごとに 1 本のスレッドで、接続を 1 本受け付けると、その接続の受信スレッドが終わるまで待ってから次の `accept` に進みます (`prod/libsrc/porter/thread/potr_connect_thread.c:755`、`1079-1085`)。接続中に届いた 2 人目の接続は、OS の待ち受けキュー (`CPLAT_SOCKET_BACKLOG_DEFAULT`、`prod/libsrc/porter/api/api_open_paths_tcp.c:206`) にとどまります。受け付けた接続の引き渡しと、経路ごとに 1 本の前提で持つ状態の作り替えが要ります。

### 接続数と参加者の識別

参加者が N 台で全組が接続済みの場合、1 経路あたりの接続数は各局で `N - 1` 本、全体で `N × (N - 1) / 2` 本です。10 台では各局 9 本、全体で 45 本です。待ち受けポートを共通化しても、接続数に応じてソケットやメモリが必要です。

送信元ポートは接続のたびに変わり得ます。接続相手のメンバー ID を照合し、サービス、経路、セッション、認証情報と対応付ける必要があります。設定上の ID と利用側に通知する `peer_id` の対応、メンバー追加時の設定反映、同一ホストでの待ち受けアドレスの制約は詳細設計で定めます。

現行の待ち受け側は、接続元のアドレスとポートを `src_addr` と `src_port` で絞り (`prod/libsrc/porter/thread/thread_connect_prepare.c:307-320`)、最初の 1 パケットを先読みしてセッションを判定します (`prod/libsrc/porter/thread/potr_connect_thread.c:851-965`)。パケットのヘッダーにメンバー ID を表す項目はありません (`prod/include/porter/porter_type.h:341-360`)。接続相手のメンバー ID を決める方法は、次の 2 案を比較します。

- 接続元のアドレスをメンバー定義のアドレスと照合する案です。パケット形式を変えずに済みます。同じアドレスを持つ参加者が 2 人いると区別できません。
- 最初のパケットにメンバー ID を載せる案です。パケット形式が変わるため、`POTR_PROTOCOL_VERSION` (現行 5、`prod/include/porter/porter_const.h:109`) の更新と、`docs/protocol.md`、`docs/interop-test.md` の更新が要ります。

## UDP GROUP の配送と識別

例えば、サービス ID 1001 に A と B が加入すると、A:12345 から B:12345 へ、B:12345 から A:12345 へ送信できます。どちらも同じ定義を読み、自局を選択します。送信元と宛先のポートが固定されるため、最初の受信で相手の送信元ポートを学習する必要がありません。

- ユニキャストでは個別送信と全員送信を選べます。2 者なら 1:1、全員が相互に送れば N:N です。N:1 では各端末が中心の参加者だけに送り、中心からは個別または全端末に送ります。
- マルチキャストでは共通のグループ アドレスに、ブロードキャストでは対象ネットワークのブロードキャスト アドレスに送ります。参加者を列挙して個別に送る必要はありません。
- 自局から戻ったデータは利用側に通知しません。同一ホスト上の別参加者や、同じ対向から冗長経路を通って届く複製との区別が必要です。

`service_id` は論理サービスを、ポートは通信の到着先を識別します。利用側には送信者を区別できる識別子を渡します。設定上のメンバー ID、API の `peer_id`、パケット上の送信者情報、再起動で変わるセッション、経路のアドレスをどう対応付けるかは未決です。

設定案では、UDP ユニキャスト GROUP と TCP GROUP で `port` と `members` の書式を共通化し、メンバー ID ごとに経路別アドレスを記載します。マルチキャストとブロードキャストでは共通の宛先と自局のインターフェイスを指定します。これらは現行の [設定仕様](../../config.md) に追加する候補です。

### 現行の識別方法

現行の受信処理が送信者を区別する手掛かりは、次の 3 つです。

- サービス ID です。受信したパケットのサービス ID が自サービスと違えば破棄します (`prod/libsrc/porter/thread/potr_recv_thread.c:742`、TCP は 912 行)。同じポートに別サービスのパケットが届いても、ここで分離できます。
- 送信元アドレスです。`thread_recv_check_src_addr` が設定の `src_addr` または `dst_addr` と照合します (`prod/libsrc/porter/thread/thread_recv_validate.c:109-216`)。N:1 のサーバーは、`src_port` の指定があればポートだけで絞り、なければすべて許可します。
- セッションです。パケットのヘッダーにある `session_id` (乱数の 32 ビット) とセッション開始時刻の組です。N:1 のサーバーは、この組でピアを検索します (`prod/libsrc/porter/thread/potr_recv_thread.c:312`、`prod/libsrc/porter/potr_peer_table.c:197-218`)。

現行の `peer_id` は、ピアを登録した時点で 1 から順に割り当てる値です (`prod/libsrc/porter/potr_peer_table.c:446-481`)。相手が再起動してセッションが変わると、別のピアとして登録され、`peer_id` も変わります。GROUP でメンバー ID をそのまま `peer_id` にすれば、再起動の前後で同じ値になり、利用側は設定から相手を特定できます。この場合、メンバー ID の値域は 1 から `UINT32_MAX - 1` です。採否は未決です。

### 自局から戻ったデータの見分け方

自局のセッション ID と開始時刻は、コンテキストが保持しています (`prod/include_internal/porter/potr_context.h:724-725`)。受信したパケットのセッションが自局のものと一致すれば、自局から戻ったデータと判定できます。この方法は IP アドレスに依存しないため、同一ホスト上の別参加者を誤って除外しません。OS のループバック設定にも依存しません。

現行の N:1 のサーバーは、ピアごとに別の自セッションを生成します (`prod/libsrc/porter/potr_peer_table.c:289`、`422-440`)。宛先ごとにセッションを分ける場合は、自局のセッションが複数になるため、照合の対象もその数だけ必要です。

マルチキャストの自己ループを OS の設定で止める案は、cplat の追加が要ります。cplat のソケット API にあるマルチキャストの設定は、送信インターフェイス、TTL、グループへの参加と離脱だけです (`app/cplat/prod/libsrc/cplat/net/socket_linux.c`、`socket_windows.c`)。`IP_MULTICAST_LOOP` を設定する関数はありません。

## 送信先と送信元に応じて状態を管理する

RAW は porter による再送を行いません。[現行のプロトコル](../../protocol.md) では RAW でも通番、順序整列、欠番検出、セッション管理が必要です。B と C が同時に送信した場合、A は両者の通番を別々に追跡します。B の欠番、FIN、再起動で C の受信状態を初期化してはいけません。

RAW の受信処理は、受信ウィンドウが満杯になった場合と、欠番の待機期限を超えた場合を切断として扱い、次に届いたパケットからセッションを再開します (`prod/libsrc/porter/thread/thread_recv_window.c:77-90`、`392-404`、`478-492`)。この処理は受信スロットの単位で動くため、送信者ごとにスロットを分ければ、B の欠番による切断は C に波及しません。

Table: UDP GROUP の状態を管理する単位の案

| 状態 | ユニキャスト | マルチキャスト、ブロードキャスト |
|---|---|---|
| 送信通番と通常モードの再送用履歴 | 送信先ごと。個別送信と全員送信で共有 | 自局のグループ送信で共有 |
| 受信通番、並べ替え、欠番、死活監視 | 送信元ごと | 送信元ごと |
| 複数経路から届く複製の判定 | 同じ参加者の同じセッションで共有 | 同じ参加者の同じセッションで共有 |

A が B、C、B の順に個別送信するとき、全宛先に共通の通番 1、2、3 を振ると B は 2 を欠番と見なします。送信先別に採番すれば B は 1、2 を受信します。UDP ユニキャストの全員送信でも、宛先ごとに個別送信と同じ系列から採番します。マルチキャストとブロードキャストの一斉送信では、全員が同じ通番系列を受信するため、送信者は履歴を共有できます。

この表の 2 つの列は、現行の 2 つの構造にそれぞれ対応します。

- ユニキャストの列は、N:1 のサーバーのピア表と同じ単位です。ピアごとに、自セッション、送信ウィンドウ、受信ウィンドウ、断片の結合バッファー、NACK の重複抑制、並べ替えの待機、経路ごとの送信先を持ちます (`prod/include_internal/porter/potr_context.h:211-309`)。
- マルチキャストとブロードキャストの列の送信側は、片方向の送信役と同じ単位です。送信ウィンドウはコンテキストに 1 つで (`prod/include_internal/porter/potr_context.h:638`)、受信者ごとの受信報告とリプレイの記録は `receivers` の表が `max_peers` を上限に持ちます (`prod/include_internal/porter/potr_context.h:684`、`prod/include_internal/porter/protocol/receiver_report.h:20-40`)。受信側には、送信元ごとの状態を持つ構造が現行にありません。

## 現行実装で確認した制約

以下のコード調査は porter のコミット `a82de75` を対象としました。2026-12-19 に、コミット `25ca0f8` で各記載を再度照合しました。この 2 つのコミットの間で `prod/` と `test/` の差分は `prod/libsrc/porter/infra/potr_trace.c` とモック 1 ファイルだけで、以下の記載には影響しません。既存の試験記録は実行条件を分けて示します。

### ポートをそろえても送信役には DATA が届かない

[UDP ソケットの初期化](../../../prod/libsrc/porter/api/api_open_paths_udp.c) では、マルチキャストの送信役と受信役はどちらもグループに加入します。送信役だけが送信インターフェイスと TTL を設定します。ブロードキャストでは送信役が送信元アドレスに、受信役が全ローカル アドレスを表す `INADDR_ANY` に bind します。共通ポート化に際しては、各方式で送信経路の選択と受信範囲の両方を検証する必要があります。

照合した結果は次のとおりです。

Table: 現行の UDP ソケットの bind と設定

| 通信種別 | 送信役 | 受信役 | 根拠 |
|---|---|---|---|
| `unicast`、`unicast_raw` | `src_addr` の `src_port` に bind | `dst_addr` の `dst_port` に bind | `api_open_paths_udp.c:81-92` |
| `multicast`、`multicast_raw` | `INADDR_ANY` の `src_port` に bind、グループに参加、送信インターフェイスと TTL を設定 | `INADDR_ANY` の `dst_port` に bind、グループに参加 | `api_open_paths_udp.c:647-684`、`698`、`706-722` |
| `broadcast`、`broadcast_raw` | `src_addr` の `src_port` に bind、ブロードキャストを許可 | `INADDR_ANY` の `dst_port` に bind、ブロードキャストを許可 | `api_open_paths_udp.c:757-810` |
| `unicast_bidir` | `src_addr` (省略時は `INADDR_ANY`) の `src_port` に bind | `dst_addr` の `dst_port` に bind | `api_open_paths_udp.c:246-380` |
| `unicast_bidir_n1` | (サーバーだけ) `dst_addr` ごとに `dst_port` に bind。すべて省略なら `INADDR_ANY` の 1 ソケット | 同左 | `api_open_paths_udp.c:393-476` |

`SO_REUSEADDR` は、bind するポートが 0 以外のときだけ有効にします (`api_open_paths_udp.c:596-607`、`668-679`、`778-789`)。ソースのコメントは、自動割り当てのポートで有効にすると同一ホストの複数ソケットに同じポートが割り当てられ、返信や PING が片方にしか届かなくなると説明しています。全局が固定の共通ポートを使う GROUP では、同一ホストの 2 人の参加者が同じアドレスとポートに bind する場合に、同じ問題が起こり得ます。

ブロードキャストの MEMBER は、送信役の bind (送信元アドレスでインターフェイスを選ぶ) と受信役の bind (`INADDR_ANY`) を 1 つのソケットで両立できません。受信用と送信用でソケットを分ける案と、`INADDR_ANY` に bind して別の手段で送信インターフェイスを選ぶ案を比較します。

[受信スレッド](../../../prod/libsrc/porter/thread/potr_recv_thread.c) の `sender_handle_packet` は RAW のパケットを受信側の DATA 処理に渡さずに終了します。通常の UDP で送信役から DATA 処理へ進むのは旧 `unicast_bidir` です。MEMBER にはソケットの初期化に加え、受信コールバックの登録、DATA の振り分け、制御パケットの処理が必要です。

`sender_handle_packet` は `potr_recv_thread.c:427-475` にあります。RAW は先頭で 1 を返して終了し (431-434 行)、`unicast_bidir` 以外は NACK を処理して 1 を返します (469-472 行)。UDP の受信スレッドはサービスに 1 本で、全経路のソケットをまとめて待ちます (`potr_recv_thread.c:142`)。受信したパケットは、N:1 のサーバーなら `n1_handle_packet` へ (766 行)、送信役なら `sender_handle_packet` へ (790 行)、それ以外は受信側の処理へ進みます。MEMBER の受信は、この 3 分岐のどれにも当てはまらないため、分岐そのものの作り替えが要ります。

### 送信に成功した 4 件のうち 3 件だけを通知した例

[既存のマルチキャスト試験記録](../past/261214-porter-udp-multicast-nn-advisory.md) では、Linux (WSL) のループバックで `multicast_raw` の受信役 C、送信役 A、B を順に開きました。A1、B1、A2、B2 の送信はすべて `POTR_OK` でしたが、C の DATA 通知は A1、B1、B2 でした。送信元ポートは自動割り当てで、暗号化は無効です。試行は 1 回で、使用したライブラリと調査対象ソースの版の一致や A2 の破棄箇所は未確認です。

[セッションの採用処理](../../../prod/libsrc/porter/thread/thread_recv_session.c) は受信スロット内で開始時刻を比較し、同時刻ならセッション ID を比較します。A と B が同じスロットを使うと、後から開始した B を採用した時点で A2 を旧セッションとして破棄し得ます。通番が異なっていても起こるため、セッションの新旧を比べる前に送信者ごとのスロットを選ぶ必要があります。再検証では送信結果、受信時の破棄理由、コールバックの通知件数を別々に記録します。

採用処理は `thread_recv_session_adopt` (`thread_recv_session.c:36-157`) です。開始時刻が大きいパケットを新しいセッションとして採用し、小さいパケットを破棄します (89-107 行)。開始時刻が同じなら、セッション ID が大きいほうを新しいとします (108-131 行)。片方向の受信役のスロットはコンテキストに 1 つで (`prod/libsrc/porter/thread/thread_recv_slot.c:30`)、A と B のパケットは同じスロットに入ります。A、B の順に開いたので B の開始時刻が大きく、B1 の採用後に届いた A2 は旧セッションとして破棄されます。試験記録の通知 (A1、B1、B2) は、この処理と整合します。

A2 の破棄箇所は、通信記録で確かめられます。受信の記録点は破棄の理由を記録し、旧セッションによる破棄は `POTR_TRACE_DISCARD_SESSION` です (`prod/include_internal/porter/trace/` の記録点の定義)。

### N:1 のピア管理と全員送信には異なる流用条件がある

[ピア表](../../../prod/libsrc/porter/potr_peer_table.c) はセッション ID と開始時刻で使用中のピアを検索し、登録時に `peer_id` を割り当て、送受信の両ウィンドウを初期化します。再起動でセッションが変わったときに同じ参加者と認める条件は別途必要です。グループ宛の一斉送信で履歴を共有する場合、全参加者に個別の送信ウィンドウを確保する費用も見直せます。

照合した結果は次のとおりです。

- ピアの検索は `potr_internal_peer_find_by_session` (`potr_peer_table.c:197-218`)、登録は `potr_internal_peer_create` (238-355 行) です。
- 未知のセッションから届いたパケットが PING のときだけ、ピアを登録します。未知のセッションの DATA は破棄します (`prod/libsrc/porter/thread/potr_recv_thread.c:338-370`)。
- ピアの数の上限は `max_peers` で、省略時は 1024 です (`prod/include_internal/porter/potr_context.h:57`)。ピア表は、サービスを開く時点で `max_peers` 個の要素を確保します (`potr_peer_table.c:108`)。
- ピアを登録するたびに、送信ウィンドウ、受信ウィンドウ、断片の結合バッファーを確保します (`potr_peer_table.c:299-326`)。ウィンドウ 1 つは `window_size × (potr_packet の大きさ + 1 + max_payload)` バイトです (`prod/libsrc/porter/protocol/window.c:69-71`)。既定値 (ウィンドウ 64、ペイロード 1,400 バイト、メッセージ 65,535 バイト) では、ピア 1 人あたり約 250 KB です。この値は定義からの試算で、実測していません。
- ピアごとに自セッションを乱数で生成します (`potr_peer_table.c:422-440`)。宛先ごとにセッションが分かれるため、宛先ごとの採番と、宛先ごとのノンスの分離が現行ですでに成り立っています。

[現行の全員送信](../../../prod/libsrc/porter/api/potr_service_send.c) は `POTR_PEER_ALL` の対象を使用中かつ接続済みのピアに絞ります。対象が 0 件なら `POTR_ERR_DISCONNECTED` を返します。ブロッキング送信では途中で失敗しても残りのピアへの登録を続け、最初の失敗を返します。通常の UDP ユニキャストと TCP では、この対象選択と失敗後の継続処理を共通化できます。送信結果の集約方法はブロッキング送信と非ブロッキング送信の両方で検討します。

対象の列挙は `potr_service_send.c:653-661`、0 件の判定は 665-671 行、ブロッキング送信の継続は 680-690 行です。非ブロッキング送信は動作が違います。全ピア分の断片を登録できる空きがなければ、どのピア宛も登録せずに `POTR_ERR_FULL` を返します (`potr_service_send.c:425-463`)。「一部の相手への送信に失敗しても、残りの相手への送信を続けます」という仕様は、現行ではブロッキング送信にだけ当てはまります。非ブロッキング送信を全員分まとめて成否を決める現行の動作のままにするかは、仕様として決める必要があります。

この全員送信は `is_multi_peer` が真のときだけ動きます (`potr_service_send.c:623`)。TCP にはピア表がありません。TCP で共通化するには、TCP の接続をピア表の単位で管理することが前提です。

### 設定の型判定と暗号化の識別情報にも影響する

[設定スキーマ](../../../prod/libsrc/porter/protocol/config_schema.c) の型マスク判定は現行の 1～10 を範囲として検査し、[公開ヘッダー](../../../prod/include/porter/porter_type.h) の `POTR_CONFIG_ROLE_ALL` は送信役と受信役の論理和です。新しい種別を追加し、7、8 を欠番にする場合は、有効な列挙値、設定項目の適用先、MEMBER を含む役割の検査をそろえます。

種別の範囲を 1〜10 と決め打ちしている箇所は 3 つあります。`config_schema.c:374`、`prod/libsrc/porter/protocol/config_check.c:302-303`、`prod/libsrc/porter/api/potr_service_open.c:569` です。7、8 を欠番にすると、範囲の比較だけでは無効な値を除けません。設定項目の適用先は `config_schema.c:18-45` のマスクの定義で、種別の名前の表は 411-420 行、エラー文に出す種別の一覧は 127 行です。

[パケットの暗号化処理](../../../prod/libsrc/porter/protocol/packet_seal.c) は `session_id` と `tx_counter` でノンスを構成します。ピアの検索に使う開始時刻は含みません。受信側でセッションを区別できても、同じ鍵でノンスが重複しない保証にはなりません。送信者間、送信先間、再起動の前後で鍵とカウンターをどう管理するかを確認します。

ノンスは 12 バイトで、`session_id` の 4 バイトと `tx_counter` の 8 バイトです (`packet_seal.c:27-37`、`144-145`、`docs/config.md` の「ノンス構成」)。`session_id` は、サービスを開くたびに乱数で決めます (`prod/libsrc/porter/api/potr_service_open.c:119`)。`tx_counter` はセッションごとに 0 から始まります (`docs/security-review.md:25`)。事前共有鍵方式で同じ鍵を使う 2 つのセッションの `session_id` が偶然一致すると、両者は同じノンスの列を使います。セッションの数を k とすると、一致する確率はおよそ `k × (k - 1) / 2^33` です。GROUP では参加者の数、宛先ごとのセッション、再起動の回数に応じて k が増えます。この確率は定義からの試算です。証明書方式は方向別の鍵を使うため (`prod/include_internal/porter/potr_context.h:680`)、条件が異なります。証明書方式の鍵の範囲は読み切れていないため、未確認点に挙げます。

### TCP のセッション照合を加入者ごとに分ける理由

[現行の TCP 状態](../../../prod/include_internal/porter/potr_context.h) は待ち受けソケットを経路別に持ちますが、受け入れたセッション ID と開始時刻はサービスに 1 組です。[接続処理](../../../prod/libsrc/porter/thread/potr_connect_thread.c) は新しいセッションを採用すると他経路の旧接続に終了を要求します。別の参加者を追加経路として登録すると、先に接続した参加者の通信を切るおそれがあります。

待ち受けソケットは `potr_context.h:819`、受け入れたセッションは 899-901 行です。新しいセッションの採用は `potr_connect_thread.c:997-1031` で、他経路の接続に閉じる要求を出し (1023 行)、接続の状態を初期化してから、受け入れたセッションを書き換えます。セッションの新旧の比較は `thread_connect_session_compare` (`prod/libsrc/porter/thread/thread_connect_prepare.c:138-175`) です。

TCP の状態は、接続中のソケット、接続の世代、送信の排他、PING の最終受信時刻、先読みバッファー、スレッドの引数まで、すべて経路の数 (`POTR_MAX_PATH`、8) を要素数とする配列です (`potr_context.h:818-917`)。受信ウィンドウ、断片の結合バッファー、相手セッション、FIN_ACK の待機状態はコンテキストに 1 組です (`potr_context.h:641`、`745-749`、`728-730`、`781-787`)。相手が 1 人である前提が、TCP の状態の全体に及んでいます。

[受信時のセッション照合](../../../prod/libsrc/porter/thread/potr_recv_thread.c) は現在、役割が RECEIVER の場合に accept で採用したセッションと照合します。両端を MEMBER に変えるときは、相手と経路を特定し、その接続を受け付けた側で照合します。[接続準備の単体テスト](../../../test/src/libporter/threadConnectPrepareTest/threadConnectPrepareTest.cc) の新旧判定に加え、再接続後に旧接続の PING や DATA が現在の状態を変えないことを確認します。

受信時の照合は `potr_recv_thread.c:932-938` です。

## 既存コンポーネントを生かす改修案

1. [通信種別の判定](../../../prod/include_internal/porter/potr_context.h) から、RAW が必ず片方向になる前提を取り除きます。配送方式、再送の有無、送受信能力、複数対向の可否、接続確立条件を個別に判定します。TCP GROUP への変更を例に、[開始処理](../../../prod/libsrc/porter/api/potr_service_open.c) のコールバック検証と [TCP 接続処理](../../../prod/libsrc/porter/thread/potr_connect_thread.c) の分岐を分けます。
2. [ピア管理](../../../prod/libsrc/porter/potr_peer_table.c) と [受信スロット](../../../prod/libsrc/porter/thread/thread_recv_slot.h) を活用します。受信スロットはすでに 1:1 と N:1 の受信状態を共通に参照できます。対向数 1 の場合も同じ処理を使えます。
3. [送信処理](../../../prod/libsrc/porter/api/potr_service_send.c) では、個別配送とグループ宛の配送を分けます。既存 N:1 の全ピアへの個別送信をマルチキャストに使うと、同じデータを参加者数だけ重複送信します。
4. パケット処理、圧縮、通番、ウィンドウ、通知、経路管理を流用します。認証、再送、フロー制御は状態を共有できる範囲を確認します。TCP のストリーム処理、再接続、UDP のグループ加入などは各方式の処理に残します。
5. RAW GROUP で相互配送と参加者管理を検証し、通常 GROUP で再送とフロー制御を検証します。旧 2 種のテストを移行し、代替動作を確認して旧実装と不要な分岐を削除します。

各項目の根拠と補足です。

- 項目 1 の判定関数は `is_tcp_type`、`is_raw_type`、`raw_base_type`、`is_oneway_udp_type` の 4 つです (`potr_context.h:62-102`)。`is_oneway_udp_type` は、RAW を対応する通常の種別に変換してから片方向の 3 種と比べます。RAW の GROUP を追加すると、この変換の行き先が 2 通りになります。
- 項目 2 の受信スロットは、受信ウィンドウ、相手セッション、並べ替えの待機、断片の結合、死活監視の各状態をポインターで参照する構造です (`thread_recv_slot.h` の `thread_recv_slot`)。`thread_recv_slot_init_ctx` がコンテキストの状態を、`thread_recv_slot_init_peer` がピアの状態を指すように初期化します (`prod/libsrc/porter/thread/thread_recv_slot.c:30`、`66`)。受信の処理 (`thread_recv_dispatch_packet` 以降) はスロットだけを見るため、送信者ごとの状態を用意すれば、そのまま使えます。
- 項目 3 の送信キューの要素は、送信先の `peer_id` をすでに持っています (`prod/include_internal/porter/infra/potr_send_queue.h:55`)。送信スレッドはサービスに 1 本で、N:1 のサーバーではピアごとに取り出して送ります (`prod/libsrc/porter/thread/potr_send_thread.c:985`、`1469`、`1639`)。

UDP GROUP ではサービス単位で送受信スレッドを、経路単位でソケットを共用する案を評価します。UDP ユニキャストで 4 台が各組み合わせに 1:1 サービスを開く場合、定義は計 6 件、各ホストのハンドルは 3 個です。GROUP では定義 1 件、各ホスト 1 ハンドルに集約できます。ユニキャストの全員送信には依然として 3 台分の配送が必要です。削減効果の検証案では、参加者数、経路数、通信量をそろえ、旧 1:1 構成と UDP ユニキャスト GROUP でホストごとの使用ポート数、ソケット数、スレッド数を比較します。削減目標の数値と合否の判定基準は未決です。プロセス数は利用側の構成に依存するため、削減効果はソケット数やスレッド数と分けて評価します。

現行のスレッドとソケットの数は、ソースから次のとおり数えられます。実測はしていません。

Table: 現行の 1 ハンドルあたりのスレッドとソケット

| 通信種別と役割 | スレッド | ソケット |
|---|---|---|
| UDP、片方向の受信役 | 受信 1、通知 1 | 経路ごとに 1 |
| UDP、送信役と旧双方向 2 種 | 受信 1、送信 1、ヘルス チェック 1、通知 1 | 経路ごとに 1 |
| TCP | 接続管理が経路ごとに 1、受信とヘルス チェックが接続中の経路ごとに各 1、送信 1、通知 1 | 接続ごとに 1。受信役は待ち受けが経路ごとに 1 |

根拠は `prod/libsrc/porter/api/potr_service_open.c` の `start_threads_udp` (385 行) と `start_threads_tcp` (305 行)、各スレッドの生成箇所 (`potr_recv_thread.c:142`、`219`、`potr_send_thread.c:165`、`potr_health_thread.c:136`、`244`、`potr_connect_thread.c:105`、`potr_notify.c:83`) です。通信記録を有効にすると、記録用のスレッドが別に動きます (`prod/libsrc/porter/trace/trace_recorder.c:373`)。

4 台、1 経路の例では、旧 `unicast_bidir` の 3 ハンドルで各ホストに 12 スレッドと 3 ソケットが要ります。UDP ユニキャスト GROUP が現行の N:1 のサーバーと同じ構成なら、4 スレッドと 1 ソケットです。TCP GROUP は事情が違います。現行の構成のまま接続ごとに受信とヘルス チェックのスレッドを持つと、相手が N - 1 人のとき、1 経路あたり `2 × (N - 1)` 本に、接続を開始する相手ごとの接続管理スレッドが加わります。TCP GROUP でスレッドを減らすには、接続ごとのスレッドをまとめる設計が別に要ります。

## 変更の勘所

調査で分かった、触る箇所と壊れやすい箇所です。

### 通信種別と役割の分岐が広く散らばっている

通信種別や役割を直接比べている箇所の数です。`grep` で数えた出現数で、コメントも含みます。

Table: 旧双方向 3 種と役割の出現数

| 対象 | ライブラリ (`prod/libsrc`、`prod/include`、`prod/include_internal`) | テスト (`test`) |
|---|---|---|
| `POTR_TYPE_UNICAST_BIDIR` | 54 か所、20 ファイル | 86 か所、23 ファイル |
| `POTR_TYPE_UNICAST_BIDIR_N1` | 29 か所、14 ファイル | 48 か所、23 ファイル |
| `POTR_TYPE_TCP_BIDIR` | 32 か所、15 ファイル | 43 か所、20 ファイル |
| `is_multi_peer` | 62 か所、14 ファイル | 55 か所、14 ファイル |
| `POTR_ROLE_SENDER`、`POTR_ROLE_RECEIVER` | 89 か所、25 ファイル | 374 か所、46 ファイル |

ライブラリで出現が多いファイルは、`potr_flow_control.c` (30)、`security/certificate.c` (14)、`api/potr_service_open.c` (11)、`protocol/config_schema.c` (10)、`thread/potr_recv_thread.c` (9)、`api/potr_service_send.c` (9)、`api/api_open_paths.c` (7) です (旧双方向 3 種と `is_multi_peer` の合計)。

「`role == POTR_ROLE_RECEIVER || type == POTR_TYPE_UNICAST_BIDIR`」の形の条件が、受信スレッドだけで 4 か所あります (`potr_recv_thread.c:490`、`507`、`547`、`648` 付近)。これは「このハンドルは DATA を受信するか」を表しています。種別を足すたびに条件を書き足す形のままだと、漏れが起きます。「DATA を送信できる」「DATA を受信できる」「相手が複数」「接続の確立を待つ」「再送する」「接続型」といった性質を返す判定関数を先に用意し、分岐をそれに置き換えてから種別を追加する順序を勧めます。

通信種別の値の範囲に意味を持たせている記載もあります。公開ヘッダーの経路の論理接続状態の説明は「type 1-6」「type 7-10」で分けています (`prod/include/porter/porter_type.h:423-424`)。欠番や追加に合わせて直します。

### 公開 API と ABI

- `potr_type` と `potr_role` に列挙子を足します。どちらも `int` と同じ大きさであることを静的に検査しています (`porter_type.h:106`、`118`)。
- `potr_service_def` にメンバーの定義と自局のメンバー ID を足す場合、構造体の大きさと配置が変わります。この構造体は、8 バイト境界に合わせる明示のパディングを持ちます (`porter_type.h` の `_pad`、`_pad_health_align8`、`_pad_flow_control_align8`)。追加するメンバーも同じ方針で配置します。可変個のメンバー定義は、証明書の設定と同じ「ポインターと個数を渡し、open の呼び出し中だけ参照する」形の前例があります (`porter_type.h:247-258`)。
- `potr_service_open_from_config()` は、自局のメンバー ID を受け取る引数がないため、引数を足すか、別の関数を足します。どちらも `exportTest.cc` の `POTR_EXPORT_FUNCTION_TABLE` と `docs/api.md` の戻り値表、スレッド セーフ表の更新が要ります (`app/porter/AGENTS.md` の「公開 API と文書の同期」)。
- `POTR_CONFIG_ROLE_ALL` の値が変わると、この定数を渡している利用側の検証の範囲が変わります。
- 既存の利用側は再コンパイルが前提です。このリポジトリの中で porter の公開 API を使っているのは `app/porter` の中だけでした (ほかの `app/` と `framework/` を `potr_service_open`、`POTR_TYPE_` で検索した結果)。

### パケット形式

ヘッダーは 88 バイトの固定長で、送信者を表す項目はセッション (`session_id` とセッション開始時刻) だけです (`porter_type.h:341-360`、`prod/include/porter/porter_const.h:175`)。メンバー ID をヘッダーに足すと、ヘッダー長、`POTR_PROTOCOL_VERSION`、封緘と解析 (`protocol/packet.c`、`protocol/packet_seal.c`)、通信記録の書式、`docs/protocol.md`、`docs/interop-test.md` に波及します。ヘッダーを変えずに済ませる案は、PING のペイロード (現行は経路の受信状態 `POTR_MAX_PATH` バイト) にメンバー ID を足す案と、送信元アドレスをメンバー定義と照合する案です。どの案でも、認証の前に受け取った ID を信用しない順序が要ります。

### 壊れやすい箇所

- フロー制御です。`potr_flow_control.c` は 4,002 行で、通信種別と N:1 の分岐が 30 か所あります。片方向の 1:1、片方向の 1:N (監視対象と除外)、双方向の 1:1、N:1 (遅いピアの切断) で別々の仕組みを持ちます。通常 GROUP がどの仕組みを使うかを決めないまま分岐を足すと、送信が止まったままになる不具合を作りやすい箇所です。設定のマスクも種別ごとに分かれています (`config_schema.c:39-45`)。
- TCP の接続の世代管理です。接続の公開、閉じる要求、回収を世代番号で管理し (`potr_context.h:827-833`)、終了処理は期限つきで待ちます。相手ごとに接続を持つ形に変えるとき、終了処理 (`api/potr_service_close.c`、569 行) の待機の単位も変わります。
- セッションの採用です。`thread_recv_session_adopt` は、スロットが 1 人の相手を表す前提で新旧を比べます。送信者ごとのスロットを選ぶ処理は、この関数より前に置きます。順序を誤ると、既存の試験記録と同じ破棄が再発します。
- ピア表のロックの順序です。`certificate_mutex` は `peers_mutex` の内側で取得する決まりです (`potr_context.h:561`)。送信 API は、`peers_mutex` を保持したまま送信しないよう、ID の一覧を先に集めています (`potr_service_send.c:637-661`)。設定からピアを先に登録する経路を足すときも、この順序を守ります。
- 通知の順序です。接続と切断の通知は、経路の論理接続状態の変化から作ります (`porter_type.h:418-436`)。参加者ごとの通知に変えるとき、N:1 の実装 (`thread/thread_recv_health.c`) が前例になります。

### Linux と Windows の差

- 同じアドレスとポートへの複数の bind です。`SO_REUSEADDR` の意味は OS で違います。ソースは両 OS の資料を `see:` で示しています (`api_open_paths_udp.c:596-607`)。TCP の待ち受けソケットにも `SO_REUSEADDR` を設定しています (`api_open_paths_tcp.c:192-193`)。同一ホストで複数の参加者が共通ポートを使う構成を許すかどうかは、両 OS の動作を実機で確かめてから決めます。
- マルチキャストの自己ループです。OS の設定で制御する場合は cplat に関数を足し、テスト用のモックも足します。porter の側でセッションを照合して除外する案なら、OS の差の影響を受けません。
- ブロードキャストの受信範囲です。特定のアドレスに bind したソケットがブロードキャストを受信できるかどうかは、OS によって違う可能性があります。現行は受信役を `INADDR_ANY` に bind して、この差を避けています。

### テストとモック

- 旧双方向 3 種または `is_multi_peer` を参照するテストは、31 ディレクトリにあります (生成物の `results` を除く)。単体テストでは `potrFlowControlTest` (5 ファイル)、`potrSendThreadTest` (4 ファイル)、`potrRecvThreadTest`、`threadRecvWindowTest` (各 2 ファイル) が多く、結合テストでは `integration/porterSendRecvTest` (5 ファイル)、`integration/certificateTest` (3 ファイル)、`integration/configFileLoadTest` が該当します。`test/libsrc/mock_porter` の 3 ファイルと `test/include` の 2 ファイルも該当します。
- `is_oneway_udp_type` などの判定関数は、テストから直接は 1 ファイルでしか使われていません。判定関数を作り替えるときは、種別ごとの期待値を表にした単体テストを先に足すと、以後の種別の追加で漏れを検出できます。
- cplat に関数を足す場合は、`mock_cplat` にも足します。モックのヘッダーを変えたら、提供元の app で `make` を実行してから porter をテストします。
- 動作確認用コマンドの `porter-test` は、役割を `sender` と `receiver` の 2 値で受け取ります (`prod/src/cmd/porter-test/porter-test.c:25`、`516`、`648`)。MEMBER と自局のメンバー ID の指定を足します。`porter-bench` と `prod/sample-config/porter-services.jsonc` も旧名称を含みます。
- 結合テストを 1 台のホストで動かすには、参加者ごとに別のループバック アドレス (127.0.0.1、127.0.0.2 など) を割り当てる方法が候補です。全員が同じアドレスと同じポートを使う構成は、前述の bind の問題に当たります。

### 文書

旧名称 (`unicast_bidir`、`tcp_bidir` とその列挙子) を含む正本の文書は 16 ファイルです。`docs/README.md`、`api.md`、`architecture.md`、`config.md`、`fin-ordering.md`、`health-check.md`、`interop-test.md`、`linux-signal.md`、`path-event.md`、`performance-measurement.md`、`protocol.md`、`security-review.md`、`sequence.md`、`sequence-bidir.md`、`sequence-data.md`、`functional-spec/trace.md` です。機能仕様 (`docs/functional-spec/`) は、通信種別の増減に合わせて同じ変更の中で見直す決まりです (`app/porter/AGENTS.md` の「機能の増減と機能仕様の同期」)。`docs/doxybook2_public/` と `docs/doxybook2_internal/` は自動生成物なので、手では直しません。

## フェーズ分けの案

実装を 8 つのフェーズに分ける案です。採否と順序はユーザーの判断事項です。各フェーズの確認は、変更を含む最も狭いディレクトリでの `make` と `make test`、Windows/MSVC での同じ確認、`.warn` ファイルの確認を共通の条件とします。

Table: フェーズ分けの案

| フェーズ | 範囲 | 対応する課題 | 完了条件 |
|---|---|---|---|
| 0 | 仕様の合意と設計 | BL-001、BL-004、BL-007 の決定事項 | 最終仕様の承認 |
| 1 | 判定関数への置き換え (動作は変えない) | BL-010 の一部 | 既存のテストが全件、変更なしで通る |
| 2 | 列挙値、役割、設定、公開 API の器 | BL-001、BL-009 の一部 | 設定の検証とエクスポートのテストが通る |
| 3 | `unicast_raw_group` | BL-003、BL-004、BL-005 | BL-005 の受け入れ条件案 |
| 4 | `multicast_raw_group`、`broadcast_raw_group` | BL-002、BL-003 | BL-002 の受け入れ条件案 (RAW の分) |
| 5 | `unicast_group`、`multicast_group`、`broadcast_group` と、旧 UDP 2 種の削除 | BL-006、BL-009 | BL-006 の受け入れ条件案、旧テストの移行 |
| 6 | `tcp_group` と、旧 `tcp_bidir` の削除 | BL-008、BL-009 | BL-008 の受け入れ条件 |
| 7 | 資源の測定、文書の同期、全体の回帰 | BL-010 | BL-010 の受け入れ条件案 |

認証と暗号化 (BL-007) は、方針をフェーズ 0 で決め、各フェーズで事前共有鍵方式と暗号化なしを動かし、証明書方式は種別ごとに対応するフェーズの中で扱います。証明書方式だけを後のフェーズにまとめる案もあります。その場合は、未対応の組み合わせを設定の検証で拒否します。

### フェーズ 0: 仕様の合意と設計

コードは変えません。次の事項を決めます。いずれも後のフェーズの作り直しを招く事項です。

- 列挙値の割り当て (値 10 を引き継ぐか、欠番にするか) と、役割の値です。
- 自局のメンバー ID を渡す API の形と、`potr_service_def` の変更です。
- メンバー ID と `peer_id` の対応です。
- 送信者を識別する方法と、パケット形式を変えるかどうかです。
- 自局から戻ったデータの除外方法と、同一ホストの複数参加者を許す範囲です。
- UDP GROUP の参加者を設定で固定するか、動的な加入も受け入れるかです。現行の N:1 のサーバーは、未知の端末を動的に受け入れます。
- 全員送信の部分的な失敗の戻り値と、非ブロッキング送信の成否の単位です。
- 同じ鍵でのノンスの重複を避ける方法です。

あわせて、費用の小さい事前確認を 2 つ行います。既存の試験記録 (A1、B1、A2、B2) を通信記録つきで再実行し、A2 の破棄理由を確定します。Linux と Windows で、同じアドレスとポートへの複数の bind と、マルチキャストの自己ループの動作を確かめます。

### フェーズ 1: 判定関数への置き換え

通信種別と役割を直接比べている分岐を、性質を返す判定関数に置き換えます。動作は変えません。最初に行う理由は、以後のすべてのフェーズが同じ分岐に手を入れるためです。先に置き換えておけば、種別の追加が判定関数の表への行の追加で済み、差分の確認が容易になります。完了条件は、既存のテストの期待値を変えずに全件が通ることです。影響がライブラリの全体に及ぶため、このフェーズの終わりに app 全体のテストを行います。全体のテストは時間がかかるため、実行の前にユーザーに確認します。

### フェーズ 2: 列挙値、役割、設定、公開 API の器

列挙子、設定の種別名、`members` などの設定項目、検証、公開 API の引数を追加します。通信の実装がまだない種別を開いた場合の戻り値を決めます (`POTR_ERR_UNSUPPORTED` が候補)。旧 3 種の値と名称の扱いを反映します。確認は `configSchemaTest`、`configCheckTest`、`configDecodeTest`、`potrConfigValidateFileTest`、`exportTest`、`porter-config-check` のテストで行います。API と設定を先に固める理由は、以後のフェーズのテストがこの入口を使うためです。

### フェーズ 3: unicast_raw_group

最初の GROUP として、RAW のユニキャストを実装します。再送とフロー制御がないため、参加者の識別、送信者ごとの受信スロット、宛先ごとの採番、自局の除外、設定からのピアの登録だけを検証できます。固定の共通ポートを使うため、ポートの学習も要りません。N:1 のピア表を、設定から先に登録する形で流用します。完了条件は BL-005 の受け入れ条件案と、BL-003 のユニキャストの分です。

### フェーズ 4: multicast_raw_group と broadcast_raw_group

共通宛先への 1 回の送信と、送信元ごとの受信スロットを実装します。ソケットの bind と設定を MEMBER 用に作ります。既存の試験記録の事象 (BL-002) を、ここで解消します。フェーズ 3 の後に置く理由は、送信者ごとの受信スロットをフェーズ 3 で作り、ここでは共通宛先の送信と、受信範囲の OS の差に集中するためです。

### フェーズ 5: 通常の UDP GROUP と旧 UDP 2 種の削除

`unicast_group` を先に実装します。現行の N:1 のサーバーがピアごとに再送とフロー制御の状態を持つため、流用できる範囲が最も広い種別です。旧 `unicast_bidir` と `unicast_bidir_n1` のテストを `unicast_group` に移し、代替の動作を確認してから、旧 2 種の実装と分岐を削除します。続けて `multicast_group` と `broadcast_group` を実装します。この 2 種は、複数の送信者に対する NACK の返送先と、1:N のフロー制御を N:N に広げる設計が新しく、このフェーズの中で最も不確かさが大きい部分です。必要なら、フェーズを 5a (`unicast_group` と旧 2 種の削除) と 5b (`multicast_group`、`broadcast_group`) に分けます。

### フェーズ 6: tcp_group と旧 tcp_bidir の削除

TCP の状態を参加者ごとに持つ形に作り替え、待ち受けの引き渡し、ID の大小による接続方向、再接続を実装します。旧 `tcp_bidir` のテストを移し、旧実装を削除します。フェーズ 2 の後であれば、UDP のフェーズ (3〜5) と独立に進められます。ただし、全員送信の対象選択と失敗後の継続処理を UDP と共通にするなら、フェーズ 5 の後が効率的です。`tcp_bidir` の利用者の移行を急ぐ場合は、フェーズ 3 の前に置く順序も成り立ちます。片方向の `tcp` を同じ構造 (相手が 1 人の特別な場合) に載せ替えるかどうかは、このフェーズの設計で決めます。

### フェーズ 7: 資源の測定、文書の同期、全体の回帰

旧 1:1 構成と GROUP の資源の比較、Linux と Windows の複数ホストの結合テスト、片方向 7 種の回帰、文書と機能仕様、サンプル設定、`porter-test` の同期を行います。文書の同期は各フェーズでも行い、ここでは全体の整合を確認します。

## 未確認点の一覧

ソースを読むだけでは確かめられなかった点と、読み切れなかった点です。

Table: 未確認点と確かめる方法

| 番号 | 未確認の内容 | 確かめる方法 |
|---|---|---|
| U-01 | 既存の試験記録で A2 が破棄された箇所。セッションの採用処理と整合するが、破棄の記録は取っていない | 通信記録を有効にして同じ手順を再実行し、A2 の受信の記録に `POTR_TRACE_DISCARD_SESSION` が出ることを見る。ライブラリとソースの版も記録する |
| U-02 | 同じアドレスとポートに複数の UDP ソケットを bind したときの、ユニキャスト、マルチキャスト、ブロードキャストの配送先 (Linux と Windows) | 両 OS で 2 つのソケットを bind し、各方式で 1 件ずつ送って届いたソケットを記録する。`api_open_paths_udp.c:596-607` の `see:` の資料も読む |
| U-03 | マルチキャストの自己ループの既定の動作と、設定の意味の OS による差 | 両 OS の資料を読み、グループに参加したソケットから送信して自分に届くかを実機で見る |
| U-04 | 特定のアドレスに bind したソケットがブロードキャストを受信できるか (Linux と Windows) | 両 OS で、特定のアドレスと `INADDR_ANY` のそれぞれに bind して受信を比べる |
| U-05 | TCP の待ち受けソケットに `SO_REUSEADDR` を設定したとき、Windows で同じポートに別のプロセスが bind できるか | `api_open_paths_udp.c` が示す Microsoft の資料を読み、Windows で 2 つのプロセスから待ち受けを試す |
| U-06 | ピア 1 人あたりのメモリの実測値。本書の約 250 KB は定義からの試算 | `sizeof(potr_internal_peer_context)` と各確保量を単体テストで出力するか、N:1 のサーバーでピア数を変えて使用量を測る |
| U-07 | フロー制御の各仕組み (片方向 1:1、1:N、双方向 1:1、N:1) が GROUP の各種別にどう対応するか。`potr_flow_control.c` は分岐の位置を数えただけで、処理は読んでいない | `potr_flow_control.c` の種別の分岐 30 か所と、`docs/config.md` の「フロー制御の設定」を読む |
| U-08 | 証明書方式の鍵の範囲 (方向別の鍵、一対多のグループ鍵) が N:N でどうなるか。`security/certificate.c` (1,518 行) と `security/potr_auth.c` (1,663 行) は読んでいない | 両ファイルと `docs/security-review.md` を読み、鍵を共有する範囲とノンスの系列を表にする |
| U-09 | N:1 のピアごとの死活監視と、接続と切断の通知の作り方の詳細 | `thread/thread_recv_health.c` (466 行) と `thread/potr_health_thread.c` (1,016 行)、`docs/health-check.md` を読む |
| U-10 | サービス終了と FIN の処理が、相手が複数の TCP でどう変わるか | `api/potr_service_close.c` (569 行)、`thread/thread_recv_fin.c`、`docs/fin-ordering.md` を読む |
| U-11 | 移行が必要なテスト ケースの件数。本書はファイルの数だけを数えた | 旧 3 種の名称でテストのソースを検索し、テスト ケースの単位で一覧にする |
| U-12 | `porter-bench` と性能測定の手順が、旧双方向の種別にどう依存するか | `prod/src/cmd/porter-bench/porter-bench.cc` と `docs/performance-measurement.md` を読む |
| U-13 | 機能仕様 (`docs/functional-spec/`) のうち、見直しが要る要件と節 | `docs/functional-spec/` の `service.md`、`delivery.md`、`session.md`、`transport.md` などを読み、通信種別に触れる要件を一覧にする |
| U-14 | 経路の優先グループ (`path_group`) とフェールバックが、参加者ごとの経路でどう動くか。ピアごとに選択状態を持つこと (`potr_context.h:220`) だけを確認した | `protocol/path_group.c`、`protocol/path_group_context.c` と `docs/config.md` の「マルチパスと優先グループ設定」を読む |
| U-15 | 現行のスレッド数とソケット数の実測値。本書の表はソースから数えた値 | 各種別でサービスを開き、プロセスのスレッド数とソケット数を OS の手段で数える |
| U-16 | リポジトリの外に porter の利用者がいるか。確認したのはこのリポジトリの中だけ | ユーザーに確認する |
