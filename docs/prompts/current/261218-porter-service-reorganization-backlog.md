<!--
生成元: agree-before-implement スキルを参考に作成
文書種別: 残課題一覧 (backlog)
最終更新日時: 2026-12-24 21:56:34 JST
最終更新エージェント: claude code / セッション ID: session_01KJc53T1R1GDcwNHSVt5a4a
稼働 OS: Linux (WSL)
上流文書: 261218-porter-service-reorganization-advisory.md
下流文書: 継続案件 `261219-porter-service-reorganization-overview.md` (未作成・削除の場合あり)
再開手順: agree-before-implement の SKILL.md を環境内で探索して読み込み、BL-001 を起点に新規案件として検討してください。対策元の残課題一覧を保持し、継続作業の進捗を記録してください。
-->

# 261218 porter のサービス再編成 残課題一覧

## 案件の識別

案件名: porter のサービス再編成  
作成日: 2026-12-18  
整理状態: 整理済み

## 残課題一覧

サービスは片方向 7 種、双方向 7 種です。双方向では全員が MEMBER です。TCP GROUP は全参加者をフルメッシュで直接結びます。双方向 7 種はすべて `POTR_PEER_ALL` による全員送信を提供します。UDP ユニキャストと TCP では `peer_id` による個別送信もできます。旧 UNICAST_BIDIR と UNICAST_BIDIR_N1 は廃止し、用途を UDP の UNICAST_GROUP に統合します。

以下は仕様を実現するための設計、実装、検証の課題です。番号は実施順を表しません。実施順の案は [アドバイザリ](261218-porter-service-reorganization-advisory.md) の「フェーズ分けの案」に示します。各課題の「着手前の調査」には、2026-12-19 に porter のコミット `25ca0f8` のソースと照合した結果を記載します。根拠のパスは `app/porter` からの相対パスで、`パス:行` の形で示します。名称に出る `POTR_ROLE_MEMBER`、`POTR_TYPE_TCP_GROUP`、`_group` の付く通信種別は、現行のソースにない案です。

継続作業での経緯と対処: 2026-12-19 に、継続案件 [261219-porter-service-reorganization-overview.md](261219-porter-service-reorganization-overview.md) で検討を開始しました。BL-001 から BL-010 の状態を「検討中」にしました。各課題をどのフェーズで扱うかは、継続案件の Q&A で決めます。

2026-12-24 に、継続案件のフェーズ 1 から 3 の実装と検証が終わりました。各課題の結果は次のとおりです。残りは、継続案件の残課題一覧 (`261219-porter-service-reorganization-backlog.md`) に転記しました。

Table: 継続案件での結果と転記先

| 課題 ID | 今回の結果 | 転記先 |
|---|---|---|
| BL-001 | 役割、名簿、メンバー ID、送信先の指定、公開 API の共通部分を実装しました | なし |
| BL-002 | 方針だけを決めました | BL-011、BL-013 |
| BL-003 | 共通のポートと、自局のアドレスの判定を実装しました。ブロードキャストのソケットの構成は残ります | BL-011 |
| BL-004 | 参加者の識別、検索、接続と切断の通知を実装しました | なし |
| BL-005 | `unicast_raw_group` を実装し、欠番の検出を RAW の 4 種でそろえました | BL-011 |
| BL-006 | 方針だけを決めました | BL-012、BL-013 |
| BL-007 | 事前共有鍵方式の鍵の導出、鍵の世代、`unicast_raw_group` の証明書方式を実装しました。共通の宛先の鍵の配り方は残ります | BL-003、BL-011 |
| BL-008 | 方針だけを決めました | BL-014 |
| BL-009 | 移行の方針だけを決めました | BL-012、BL-014 |
| BL-010 | 全体の回帰と、`unicast_raw_group` の資源の数を確かめました。旧種別との比較は残ります | BL-015 |

Table: サービス再編成で仕様と検証方法を決める課題

| 課題 ID | 題名 | 区分 | 優先度 / 影響度 | 状態 |
|---|---|---|---|---|
| BL-001 | サービス定義と公開 API の統一 | 事前検討で抽出 | 未定 | 対応済み (261219-porter-service-reorganization) |
| BL-002 | マルチキャストの N:N 相互配送 | 過去 backlog からの転記 | 未定 | 次フェーズへ転記 (261219-porter-service-reorganization) |
| BL-003 | UDP 共通ポートと配送先の選択 | 事前検討で抽出 | 未定 | 対応済み (261219-porter-service-reorganization) |
| BL-004 | 参加者の識別と接続・切断通知 | 事前検討で抽出 | 未定 | 対応済み (261219-porter-service-reorganization) |
| BL-005 | RAW GROUP の送受信と欠番検出 | 事前検討で抽出 | 未定 | 次フェーズへ転記 (261219-porter-service-reorganization) |
| BL-006 | 通常 UDP GROUP の再送とフロー制御 | 事前検討で抽出 | 未定 | 次フェーズへ転記 (261219-porter-service-reorganization) |
| BL-007 | 認証と暗号化の状態管理 | 事前検討で抽出 | 未定 | 次フェーズへ転記 (261219-porter-service-reorganization) |
| BL-008 | TCP GROUP のフルメッシュ接続と全員送信・個別送信 | 事前検討で抽出 | 未定 | 次フェーズへ転記 (261219-porter-service-reorganization) |
| BL-009 | 旧双方向 UDP 2 種と TCP の移行 | 事前検討で抽出 | 未定 | 次フェーズへ転記 (261219-porter-service-reorganization) |
| BL-010 | リソースの共用と回帰検証 | 事前検討で抽出 | 未定 | 次フェーズへ転記 (261219-porter-service-reorganization) |

## BL-001 サービス定義と公開 API の統一

### 概要とリスク

同じ定義から各局が自分の役割と経路を選べるようにします。TCP GROUP は共通のメンバー定義と自局のメンバー ID から相手ごとの接続方向を自動で決めます。

### 推奨される対応策

TCP GROUP ではメンバー ID の値域、重複や自局の未登録を検出する方法、メンバー変更時の設定反映、設定上の ID と `peer_id` の対応を定めます。UDP GROUP では静的登録と動的加入の適用範囲を定めます。通信種別ごとに必須項目、既定値、無効な組み合わせを決めます。構造体と設定ファイルの両方で、open への MEMBER 指定と専用の join 関数を比較します。コールバックの要否、送受信時の `peer_id`、`POTR_PEER_NA` の扱い、エラー、スレッド安全性、close 後の識別子の寿命を定めます。

### 全員送信の共通仕様と設計課題

`unicast_raw_group` は自局を除く設定済みの全参加者を対象とします。未検出や切断中の相手も含め、複数経路を持つ相手は 1 人と数えます。

`unicast_group` と `tcp_group` の全員送信では、送信 API の呼び出し時点で接続済みの相手を対象とします。自局と未接続の相手を除き、同じ相手の複数経路を 1 人として扱います。対象が 0 人なら `POTR_ERR_DISCONNECTED` を返します。途中で接続した相手を追加せず、後から接続した相手にも過去のデータを送りません。

一部の相手への送信が失敗しても、残りの相手への送信を続けます。送信中の切断と再接続を区別する方法、部分成功時の戻り値、失敗した相手の通知方法、遅い相手への送信待ちの扱いを決めます。成功済みの相手への重複送信を避けるため、利用側が再試行できる範囲も明記します。

### 受け入れ条件案

14 種の有効な役割、送信先、通知、禁止操作と戻り値を一覧にします。同じ定義を A と B が読み、自局の選択だけで通信できます。設定検証と直接指定で同じ矛盾を検出できます。

通常の UDP ユニキャストと TCP の両方で、自局 A に対して B、C が接続済み、D が未接続の状態で全員送信します。損失のない環境で B、C は各 1 件、A、D は 0 件の通知を受けます。D が送信処理中に接続しても今回のデータは届かず、次の全員送信から対象になります。全対向の切断時には `POTR_ERR_DISCONNECTED` を確認します。対象確定後に一部の送信を失敗させ、残りの相手への送信が続くことも確認します。

### 着手前の調査

フェーズ分けの案では、決定事項をフェーズ 0、実装をフェーズ 2 で扱います。

- 自局のメンバー ID を渡す場所が、現行の公開 API にありません。`potr_service_open()` の引数は、グローバル設定、サービス定義、役割、コールバック、ハンドル、通信記録の設定のパスです。`potr_service_open_from_config()` の引数は、設定のパス、サービス ID、役割、コールバック、ハンドルです (`test/src/libporter/exportTest/exportTest.cc:17-22`)。引数を足すか、関数を足すか、`potr_service_def` にメンバーを足すかを決めます。
- `potr_service_def` にメンバーの一覧を足すと、構造体の大きさが変わります。可変個の指定は、証明書の設定 (`pinned_certs` と個数) と同じ、ポインターと個数を渡して open の呼び出し中だけ参照する形が前例です (`prod/include/porter/porter_type.h:247-258`)。構造体は 8 バイト境界に合わせる明示のパディングを持つため、追加するメンバーも同じ方針で配置します。
- 役割は `POTR_ROLE_SENDER` (1) と `POTR_ROLE_RECEIVER` (2) だけです (`prod/include/porter/porter_type.h:115-116`)。ほかの値は `potr_service_open()` が `POTR_ERR_INVALID_ARGUMENT` で拒否します (`prod/libsrc/porter/api/potr_service_open.c:528-533`)。設定の検証の役割は `POTR_CONFIG_ROLE_SENDER` (0x1)、`POTR_CONFIG_ROLE_RECEIVER` (0x2) とその論理和の `POTR_CONFIG_ROLE_ALL` です (`prod/include/porter/porter_type.h:468-472`)。役割から検証のビットへの変換は `prod/libsrc/porter/protocol/config_check.c:517-524` です。
- 通信種別の範囲を 1〜10 と決め打ちしている箇所が 3 つあります (`prod/libsrc/porter/protocol/config_schema.c:374`、`prod/libsrc/porter/protocol/config_check.c:302-303`、`prod/libsrc/porter/api/potr_service_open.c:569`)。設定項目の適用先のマスクは `config_schema.c:18-45`、種別の名前の表は 411-420 行です。マスクは `1U << 種別値` の 32 ビット値なので、種別値が 31 以下なら型を変えずに済みます。
- 設定ファイルに `port`、`members`、`addr1` のキーはありません。値の種類にオブジェクトがなく、入れ子は文字列の配列だけです (`prod/include_internal/porter/protocol/config_schema.h` の `POTR_CONFIG_VAL_*`)。ID をキーにしたオブジェクトの解析と、重複や自局の未登録の検査は、新しく作ります。解析は `protocol/config_decode.c` (1,910 行)、検査は `protocol/config_check.c` (1,508 行) です。
- コールバックは、RECEIVER で必須、SENDER は `unicast_bidir` と `tcp_bidir` でだけ必須で、ほかの種別の SENDER に指定すると失敗します (`prod/libsrc/porter/api/potr_service_open.c:158-180`、`521-526`)。MEMBER では必須とする案が自然です。
- 現行の `peer_id` は、ピアの登録時に 1 から順に割り当てます (`prod/libsrc/porter/potr_peer_table.c:446-481`)。相手の再起動で値が変わります。メンバー ID をそのまま `peer_id` にすれば、再起動の前後で同じ値になります。予約値は `POTR_PEER_NA` (0) と `POTR_PEER_ALL` (`UINT32_MAX`) なので (`prod/include/porter/porter_type.h:391-398`)、この案ではメンバー ID の値域が 1 から `UINT32_MAX - 1` になります。
- 現行で `peer_id` を解釈するのは N:1 のサーバーだけで、ほかの種別は読まずに送信します (`prod/libsrc/porter/api/potr_service_send.c:729-730`)。「14 種の送信先と禁止操作の一覧」を作るとき、片方向 7 種で `POTR_PEER_NA` 以外を渡した場合の扱いも決めます。現行と変えると、既存の利用側に影響します。
- 現行の全員送信の戻り値は、ブロッキング送信と非ブロッキング送信で成否の単位が違います。ブロッキング送信は、失敗しても残りのピアへの登録を続け、最初の失敗を返します (`prod/libsrc/porter/api/potr_service_send.c:680-690`)。非ブロッキング送信は、全ピア分の空きがなければ、どのピア宛も登録せずに `POTR_ERR_FULL` を返します (`potr_service_send.c:425-463`)。「一部の相手への送信が失敗しても、残りの相手への送信を続けます」を非ブロッキング送信にも適用するかを決めます。
- 受け入れ条件案の「D が送信処理中に接続しても今回のデータは届かず」は、現行の実装と整合します。対象の ID の一覧を `peers_mutex` の下で先に集め、ロックを外してから登録するためです (`potr_service_send.c:637-661`)。
- 公開 API を変えるときは、`exportTest.cc` の表、`docs/api.md` の戻り値表とスレッド セーフ表、`docs/functional-spec/` を同じ変更で見直します (`app/porter/AGENTS.md`)。

未確認: リポジトリの外に porter の利用者がいるかは確認していません。このリポジトリの中で公開 API を使うのは `app/porter` の中だけでした。

#### 設計前の確認の結果: U-13 機能仕様の見直し箇所

2026-12-19 に、porter のコミット `bd65e49` 時点のソースと文書を読んで確かめた結果です (codex による読解)。根拠のパスは `app/porter` からの相対パスです。「推測」と書いた箇所は事実ではありません。

##### U-13 機能仕様で見直す要件と節

現行の要件と節を左に、見直しの見込み (推測) を右に示します。「要」は現行の対象や条件を変更または補足する箇所、「確認」は方針次第で変わる箇所、「維持」は原則を引き継げる箇所です。要件はファイル名を大文字にしたカテゴリごとに F = FUNC、Q = QUAL、S = CONS、C = COMP と略記します。例えば service.md の F3 は POTR-SERVICE-FUNC-003 です。行番号は要件表と本文の両方を示します。

判断の前提は、名簿と共通ポート (docs/prompts/current/261219-porter-service-reorganization-lightadr.md:130-132)、自局の識別と peer_id の固定 (docs/prompts/current/261219-porter-service-reorganization-lightadr.md:158-162)、送信元照合 (docs/prompts/current/261219-porter-service-reorganization-lightadr.md:188-191)、全員送信と個別切断 (docs/prompts/current/261219-porter-service-reorganization-lightadr.md:242-246)、TCP 移行 (docs/prompts/current/261219-porter-service-reorganization-lightadr.md:274-276) です。

Table: 通信種別、役割、構成、識別に関する見直し

| 要件と根拠 | 関連する節 | 見込みと理由 (推測) |
|---|---|---|
| 要件なし docs/functional-spec/README.md:18-37 | 機能仕様一覧、変更時の扱い | 確認。既存カテゴリで収まる場合も、名簿と参加者識別の参照先を示せます |
| F1 docs/functional-spec/base.md:28 | 失敗の区分 docs/functional-spec/base.md:48-61 | 維持。切断、引数不正、非対応、容量不足の区分がすでにあります |
| F1、3、4、6 docs/functional-spec/transport.md:29-34 | 到達範囲、役割、双方向 docs/functional-spec/transport.md:46-62、docs/functional-spec/transport.md:84-87 | 要。3 区分、TCP は一対一だけ、多対一だけの返信用識別子、開始側と待機側の二分を改めます |
| F5、7、Q1 docs/functional-spec/transport.md:33-35、docs/functional-spec/transport.md:40 | 所在、再接続、送信元の限定 docs/functional-spec/transport.md:64-83、docs/functional-spec/transport.md:89-95 | 要。参加者別の再接続と名簿照合を加え、無制限受信の対象を限定します |
| F2、8-11、Q2、S1 docs/functional-spec/transport.md:30、docs/functional-spec/transport.md:36-42 | 下位通信、送信時刻、受信バッファー docs/functional-spec/transport.md:72-82、docs/functional-spec/transport.md:97-118 | 維持。境界復元や OS への要求は共通です。TCP の途中切断は相手ごとに扱います |
| C1-2 docs/functional-spec/transport.md:43-44 | 通信形式の互換条件 docs/functional-spec/transport.md:105-109 | 要。版不一致時の破棄を維持し、メンバー識別と鍵変更を同じ版で扱います |
| F1、3、5 docs/functional-spec/transport.md:29-33 | 範囲外、前提、選択 docs/functional-spec/transport.md:120-158、docs/functional-spec/transport.md:160-198 | 要。TCP の複数相手の除外と、所在が未確定なら多対一という選択例を見直し、名簿と逆方向の通過条件を示します |
| F1-3、8 docs/functional-spec/service.md:25-27、docs/functional-spec/service.md:32 | 開始、役割、選択 docs/functional-spec/service.md:41-58、docs/functional-spec/service.md:129-143 | 要。1 ハンドルで参加する自局の指定と一意に決まる場合の取得を加え、MEMBER と接続方向を分けます |
| F7-8 docs/functional-spec/service.md:31-32 | 受信と状態変化、前提 docs/functional-spec/service.md:60-69、docs/functional-spec/service.md:116-128 | 要。通知に相手の識別を加えます。片方向送信なら通知先任意という記述に RAW ユニキャストの登録不可を反映します |
| F4-6、9、Q3 docs/functional-spec/service.md:28-30、docs/functional-spec/service.md:35-36 | 有効期間、終了 docs/functional-spec/service.md:71-94 | 要。全相手への終了と個別切断、待機期限、利用側が閉じた場合の通知抑止を区別します |
| F11-12 docs/functional-spec/service.md:38-39 | 通知順序と継続不能 docs/functional-spec/service.md:96-106 | 確認。サービス単位の直列通知と相手単位の切断を両立させ、資源不足が全体に及ぶ条件を明記します |
| F1、4、12、Q2、5 docs/functional-spec/config.md:27-29、docs/functional-spec/config.md:37-42 | 受け取り、検証、事前取得 docs/functional-spec/config.md:46-53、docs/functional-spec/config.md:136-148、docs/functional-spec/config.md:192-198 | 要。旧名拒否、GROUP 専用ポート、全 GROUP の名簿、範囲に対応する ID と自局の一意性を検証する段階を分けます |
| F10-11 docs/functional-spec/config.md:35-36 | フロー制御、依存条件 docs/functional-spec/config.md:94-128、docs/functional-spec/config.md:149-169 | 要。多対一の待ち受け側と一対多の受信側に限定した監視、除外、容量の条件を配送方式別にします |
| Q5 docs/functional-spec/config.md:42 | TTL docs/functional-spec/config.md:129-134 | 要。現行の multicast 2 種に限る条件と受信役の例外を見直します |
| F8-9、Q4 docs/functional-spec/config.md:33-34、docs/functional-spec/config.md:41 | 優先グループ、証明書、選択 docs/functional-spec/config.md:171-190、docs/functional-spec/config.md:218-229 | 確認。優先度と証明書名を全局共通にできる範囲を定めます |
| F1-3、Q1-2、S1 docs/functional-spec/session.md:26-32 | 開始、切り替え、不受理、時刻の制約 docs/functional-spec/session.md:35-57、docs/functional-spec/session.md:75-85 | 要。新旧を送信元ごとに判定し、別人の受信状態や再送に影響させません |
| F4 docs/functional-spec/session.md:29 | 送信元の識別 docs/functional-spec/session.md:59-65 | 要。終了後に他者へ再割り当てできる通信中だけの ID を、名簿の ID とセッションの新旧に分けます |

Table: 配送、通知、経路に関する見直し

| 要件と根拠 | 関連する節 | 見込みと理由 (推測) |
|---|---|---|
| F1-4、6、11、Q1-3、S1-2 docs/functional-spec/delivery.md:43-47、docs/functional-spec/delivery.md:52、docs/functional-spec/delivery.md:70-72、docs/functional-spec/delivery.md:76-77 | 順序、欠落、再送、待ち時間 docs/functional-spec/delivery.md:83-122 | 要。宛先別の履歴と共通送信の履歴、送信者別の順序、重複、再送要求の集中防止を区別します |
| F7-8、16、29 docs/functional-spec/delivery.md:48-49、docs/functional-spec/delivery.md:56、docs/functional-spec/delivery.md:68 | RAW、容量超過、切断 docs/functional-spec/delivery.md:123-129、docs/functional-spec/delivery.md:353-386 | 要。欠落、REJECT、容量超過、遅い相手による切断対象と通知する ID を限定します |
| F9-10 docs/functional-spec/delivery.md:50-51 | 受け付け、待機、終了 docs/functional-spec/delivery.md:130-141、docs/functional-spec/delivery.md:364-369 | 要。個別と全員の対象確定、全件分の容量確保、完了と部分失敗、RAW の未接続時を加えます |
| F12-13、17-18、25-27、Q4-6、S3 docs/functional-spec/delivery.md:53-54、docs/functional-spec/delivery.md:57-58、docs/functional-spec/delivery.md:64-66、docs/functional-spec/delivery.md:73-78 | 抑制、範囲、初回、回復、再開 docs/functional-spec/delivery.md:142-244 | 要。共有する容量と相手別の送出許可を分け、再送なしの適用除外を確認します |
| F20-24、30、S4 docs/functional-spec/delivery.md:59-63、docs/functional-spec/delivery.md:69、docs/functional-spec/delivery.md:79 | 一対多、除外と復帰、監視対象 docs/functional-spec/delivery.md:245-298 | 要。各送信者が共通宛先の受信者を監視する場合、名簿と活動中の人数を区別します |
| F15、28-29 docs/functional-spec/delivery.md:55、docs/functional-spec/delivery.md:67-68 | 多対一の配分、相手別停止、切断 docs/functional-spec/delivery.md:299-352 | 要。待ち受け側だけの配分と遅い相手の切断を、各 MEMBER の送受信にどう適用するか定めます |
| C1-2 docs/functional-spec/delivery.md:80-81 | 範囲外、前提、選択 docs/functional-spec/delivery.md:388-462 | 確認。通番と抑制要求の互換条件、保持量と相手数、通信種別別の選択例を照合します |
| F1-3、5-6 docs/functional-spec/message.md:27-32 | 分割、復元、一括、圧縮 docs/functional-spec/message.md:53-81 | 確認。分割片は同一送信者内で復元し、異なる宛先を一括しません。圧縮原則は共通です |
| F1-5、8、12、Q1-2 docs/functional-spec/health.md:28-35、docs/functional-spec/health.md:39-41 | 監視、確立、切断、双方向 docs/functional-spec/health.md:46-75、docs/functional-spec/health.md:84-97 | 要。最初の有効受信と両方向の確認を区別し、同じ状態の通知抑止を参加者単位にします |
| F6-7 docs/functional-spec/health.md:33-34 | 経路通知、利用側の終了 docs/functional-spec/health.md:76-83、docs/functional-spec/health.md:115-122 | 要。サービス全体、参加者、経路の区別と個別切断の通知条件を示します |
| F9-11、Q3、C1 docs/functional-spec/health.md:36-38、docs/functional-spec/health.md:42-44 | 受信報告、管理と離脱 docs/functional-spec/health.md:98-114 | 要。報告先と時刻の分散、上限超過、活動対象からの除外と名簿の存続を区別します |
| F8、S1 docs/functional-spec/health.md:35、docs/functional-spec/health.md:43 | 前提、選択 docs/functional-spec/health.md:131-159 | 要。監視間隔 0 で確立不可という記述の対象と RAW の送信可否を明示します |
| F2-3、8、S1-2、Q1 docs/functional-spec/multipath.md:26-27、docs/functional-spec/multipath.md:31、docs/functional-spec/multipath.md:38-40 | 構成、重複、前提 docs/functional-spec/multipath.md:42-54、docs/functional-spec/multipath.md:139-146、docs/functional-spec/multipath.md:162-183 | 確認。経路数の上限は維持できても重複排除には送信者とセッションの区別が必要です |
| F9-14 docs/functional-spec/multipath.md:32-37 | 選択、切り戻し、不達、送り直し、制御、指針 docs/functional-spec/multipath.md:55-138、docs/functional-spec/multipath.md:184-205 | 要。双方向なら全体切断、一対多なら全経路送出という規則が共通宛先 GROUP で重なります。TCP の送り直しも相手別です |
| F4-6 docs/functional-spec/multipath.md:28-30 | 経路通知と順序 docs/functional-spec/multipath.md:147-161 | 要。経路番号順の後に通知する対象と全経路の状態をどの相手について示すかを定めます |

Table: 通信保護と記録に関する見直し

| 要件と根拠 | 関連する節 | 見込みと理由 (推測) |
|---|---|---|
| F1-5、Q1-5、S1、C1 docs/functional-spec/security.md:28-32、docs/functional-spec/security.md:38-45 | 適用、保護範囲、改ざん、鍵指定 docs/functional-spec/security.md:47-92 | 要。固定の入力鍵と実際のセッション鍵を区別し、参加者識別の保護、送出値の一意性、送信者別のリプレイ検査を定めます |
| F6-9、S2 docs/functional-spec/security.md:33-36、docs/functional-spec/security.md:44 | 相互認証、確立、認証前と失敗 docs/functional-spec/security.md:93-115、docs/functional-spec/security.md:126-133 | 要。相手名のいずれかとの一致と特定メンバーへの対応を区別し、未認証時の状態と失敗の影響を限定します |
| F10 docs/functional-spec/security.md:37 | グループ鍵、範囲外、前提、選択 docs/functional-spec/security.md:116-125、docs/functional-spec/security.md:135-177 | 要。送信者ごとの配布先と共通鍵保有者による偽装の限界を明記します |
| F25-28、30、33、36 docs/functional-spec/trace.md:51-56、docs/functional-spec/trace.md:59-62 | 記録の単位、項目、保護 docs/functional-spec/trace.md:241-301 | 確認。新種別、参加者、宛先ごとの送出結果、名簿照合失敗、経路複製を区別できるか確認します |
| F39、42、44、46、50-51 docs/functional-spec/trace.md:65-72、docs/functional-spec/trace.md:77-78 | 使用率、停滞、役割表 docs/functional-spec/trace.md:304-367 | 要。旧双方向 3 種とサーバーの全ピア要求を置き換えます。RAW を片方向だけとする除外理由は使えません |
| F52-61、C1 docs/functional-spec/trace.md:79-89 | 抑制の互換条件 docs/functional-spec/trace.md:368-447、範囲外 docs/functional-spec/trace.md:559-566 | 要。版 6 の明記と版 5 の除外、相手別の要求解除、切断時の積算、共通宛先の監視を見直します |
| F71、78、C2、Q6-7 docs/functional-spec/trace.md:99、docs/functional-spec/trace.md:108-113 | 設定共有、終了、解析、前提 docs/functional-spec/trace.md:137-138、docs/functional-spec/trace.md:472-557、docs/functional-spec/trace.md:568-588 | 確認。役割別に設定できない例と全相手の終了記録を照合します。片方向性能の条件と記録形式の版は通信の版と分けます |

###### 設計で判断が要る点

- 名簿、自局の一意な識別、個別と全員の送信、個別切断について、どの機能に独立した要件を追加するか。既存の多対一の要件から残す目的は何か (AGENTS.md:33-47)。
- 参加者単位とサービス単位の失敗、接続、切断をどう区別し、サービス管理、配送、死活監視、経路の各仕様に共通の通知順をどう示すか。
- 共通宛先 GROUP における一対多と双方向の適用条件をどう分けるか。RAW の記録抑制、通常 UDP の受信報告、TCP の再接続にそれぞれどの条件を適用するか。

## BL-002 マルチキャストの N:N 相互配送

### 概要とリスク

過去 backlog からの転記です。転記元は [UDP マルチキャスト N:N 通信の BL-001](../past/261214-porter-udp-multicast-nn-backlog.md) です。1:N 用の受信状態を複数送信者で共有すると、別の送信者のセッションを採用した時点で先の送信者のデータを破棄するおそれがあります。

### 推奨される対応策

`multicast_raw_group` と `multicast_group` で送信元を通知し、参加者ごとに受信状態を分けます。加入先、送信インターフェイス、TTL、ループバックと自局除外の関係を決めます。通常モードの再送は BL-006、暗号化は BL-007 と合わせて扱います。

### 受け入れ条件案

損失のない環境で別ホストの A、B、C が同じグループ、ポート、サービス ID で同時に各 1 件を送信します。相互の 6 通りを各 1 回、自局分を 0 回通知します。C が A1、B1、A2、B2 を受けても各送信者内の順序を保ちます。A の欠番や再起動で B から C への配送が途切れず、既存 1:N の送信元制限も維持できます。

### 着手前の調査

フェーズ分けの案では、RAW をフェーズ 4、通常をフェーズ 5 で扱います。

- 概要の「別の送信者のセッションを採用した時点で先の送信者のデータを破棄するおそれ」は、ソースで裏付けが取れました。片方向の受信役の受信スロットはコンテキストに 1 つです (`prod/libsrc/porter/thread/thread_recv_slot.c:30`)。`thread_recv_session_adopt` は、開始時刻が大きいセッションを採用し、小さいセッションのパケットを破棄します (`prod/libsrc/porter/thread/thread_recv_session.c:36-157`)。転記元の試験記録の通知 (A1、B1、B2) は、この処理と整合します。
- 未確認: 試験記録の A2 が実際にこの箇所で破棄されたかは、記録がありません。通信記録を有効にして再実行し、A2 の受信の記録に `POTR_TRACE_DISCARD_SESSION` が出ることを見れば確定できます。
- 現行のマルチキャストは、送信役と受信役のどちらも `INADDR_ANY` に bind してグループに参加します。ポートは送信役が `src_port`、受信役が `dst_port` です。送信インターフェイスと TTL を設定するのは送信役だけです (`prod/libsrc/porter/api/api_open_paths_udp.c:647-684`、`698`、`706-722`)。MEMBER は、`dst_port` に bind し、グループに参加し、送信インターフェイスと TTL も設定する形になります。
- 受信側に、送信元ごとの状態を持つ構造が現行にありません。N:1 のピア表 (`prod/include_internal/porter/potr_context.h:211-309`) は、ピアごとに送信ウィンドウと自セッションも持ちます。共通宛先に送る GROUP では、送信ウィンドウと自セッションは自局に 1 つで足りるため、ピア表をそのまま使うと、使わないメモリを参加者の数だけ確保します。受信の状態だけを送信元ごとに持つ形を検討します。
- 送信元を見分ける手掛かりは、セッション (`session_id` と開始時刻) と送信元アドレスです。パケットのヘッダーにメンバー ID の項目はありません (`prod/include/porter/porter_type.h:341-360`)。マルチキャストとブロードキャストで参加者を設定に列挙しない場合、利用側に渡す識別子を何から作るかを BL-004 で決めます。
- 自局の除外は、受信したパケットのセッションを自局のセッション (`potr_context.h:724-725`) と照合する方法が候補です。IP アドレスに依存しません。
- 未確認: OS がマルチキャストを自ソケットへ折り返す既定の動作と、その設定の意味の OS による差は確かめていません。cplat に `IP_MULTICAST_LOOP` を設定する関数はありません (`app/cplat/prod/libsrc/cplat/net/socket_linux.c`、`socket_windows.c`)。両 OS の資料と実機で確かめます。
- 受け入れ条件案の「既存 1:N の送信元制限も維持」の対象は、`thread_recv_check_src_addr` です (`prod/libsrc/porter/thread/thread_recv_validate.c:109-216`)。

#### 設計前の確認の結果: U-01 マルチキャストの試験記録の再実行

2026-12-19 に、試験記録の手順 (`../past/261214-porter-udp-multicast-nn-advisory.md` の「既存ライブラリで送信役を交互に切り替えた結果」) を、一時ディレクトリの再現プログラムで 5 回実行した結果です (codex による実行)。porter のコミットは `46eec1e`、`prod/lib/libporter.so` の SHA-256 は `1f9773496c20` で始まり、現在のソースからビルドされたものです (過去の試験のライブラリとは異なります)。通信記録 (`verbosity: full`) と GDB を併用しました。

- 5 回とも、4 件の送信はすべて `POTR_OK` で、C は A1、B1、A2、B2 をすべて受信しました。C の DATA の通知は A1、B1、B2 の 3 件で、A2 は通知されませんでした。
- A2 の判定の直前に採用済みだったセッションは B (B1 のセッション) で、A の開始時刻は B より早く、`thread_recv_session_adopt` の旧セッションの条件 (`prod/libsrc/porter/thread/thread_recv_session.c:90-107`) に当たりました。GDB で、採用処理が 0 (採用しない) を返したことを確かめました。見立て (B のセッションを採用した後に、A のパケットを旧セッションとして破棄する) と一致します。
- 見立てと違った点: A2 の受信の記録は `POTR_TRACE_RESULT_OK` で、`POTR_TRACE_DISCARD_SESSION` は記録されませんでした。採用処理が 0 を返した分岐 (`prod/libsrc/porter/thread/thread_recv_dispatch.c:136-139`) は、理由を記録せずに戻ります。この点は、継続案件の残課題一覧 (`261219-porter-service-reorganization-backlog.md`) の BL-001 に記録しました。

第 1 回の抜粋 (送信と通知、C の B1 と A2 の受信の記録、GDB の A2 の判定) を示します。`current` は判定の直前の採用済みのセッション ID、`return=0` は採用しなかったことを表します。

```text
send A1 0
C DATA A1 size=2
send B1 0
C DATA B1 size=2
send A2 0
send B2 0
C DATA B2 size=2
porter-trace-648781-20261219T074535Z-911718-0001.pcapng@204 dir=2 flags=0001 start=1797666335.435239478 session=3042798399 seq=0 result=0 body=0000000000024231
porter-trace-648781-20261219T074535Z-911718-0001.pcapng@348 dir=2 flags=0001 start=1797666335.332240811 session=203265303 seq=1 result=0 body=0000000000024132
slot=0x79464a1faa80 session=203265303 seq=1 current=3042798399
return=0
```

## BL-003 UDP 共通ポートと配送先の選択

### 概要とリスク

同じポートに届くパケットには自局からの折り返しや別サービス宛のデータが混在し得ます。IP アドレスだけで自局を判断すると、同じホストの別参加者も除外し得ます。

### 推奨される対応策

経路別の bind、送受信ソケットの共用、ポート再利用、同一ホストの複数プロセスの対応範囲を決めます。ユニキャストは個別と全員、ブロードキャストは対象ネットワークへの一斉送信を扱います。`unicast_raw_group` では、自局以外の設定が 0 件の場合の設定検証と、認証が未完了の宛先への送信要求の扱いを定めます。`unicast_group` は BL-001 の共通仕様に従い、接続済みの相手を対象とします。

### 受け入れ条件案

Linux と Windows で A:12345 と B:12345 の双方から先に送信できる構成を確認します。3 者で個別配送の宛先、全員配送、自己通知の抑止、別サービスや別グループとの分離を確認します。同居を許さない場合は競合時の動作を確認します。

`unicast_raw_group` に A、B、C を設定し、証明書認証とヘルス チェックを無効にします。A だけを起動して `POTR_PEER_ALL` で初回送信し、送信先が B と C の両方であることを送信側で確認します。B、C からの受信前でも、未検出を理由に送信を拒否しないことを確認します。

マルチキャストとブロードキャストは RAW、通常ともに、受信者を検出していなくても `POTR_PEER_ALL` で共通宛先へ送信できます。個別送信は拒否し、参加者数に応じて同じパケットを重複送信しないことを確認します。

`broadcast_raw_group` と `broadcast_group` はそれぞれ、損失のない環境で同じブロードキャスト範囲の別ホスト A、B、C が各 1 件を送信します。各ホストで他の 2 者から各 1 件、全体で 6 件の DATA 通知を確認します。自局分は各ホスト 0 件とします。

### 着手前の調査

フェーズ分けの案では、ユニキャストをフェーズ 3、マルチキャストとブロードキャストをフェーズ 4 で扱います。

- 別サービス宛のデータの分離は、現行ですでに成り立ちます。受信スレッドは、パケットのサービス ID が自サービスと違えば破棄します (`prod/libsrc/porter/thread/potr_recv_thread.c:742`)。
- 現行の UDP ソケットの bind は、アドバイザリの「現行の UDP ソケットの bind と設定」の表のとおりです。`SO_REUSEADDR` は、bind するポートが 0 以外のときだけ有効にします (`prod/libsrc/porter/api/api_open_paths_udp.c:596-607`、`668-679`、`778-789`)。
- 同一ホストの複数の参加者が同じアドレスと共通ポートに bind する構成は、問題が起こり得ます。ソースのコメントは、同じローカル ポートを複数のソケットが持つと、返信や PING が片方にしか届かなくなると説明しています (`api_open_paths_udp.c:596-602`)。同居を許す場合は、参加者ごとに別のアドレスを使う構成に限る案が候補です。1 台での結合テストも、参加者ごとに別のループバック アドレスを使う方法が候補です。
- 未確認: 同じアドレスとポートに複数の UDP ソケットを bind したときの、各方式の配送先 (Linux と Windows) は確かめていません。両 OS で 2 つのソケットを bind し、ユニキャスト、マルチキャスト、ブロードキャストを 1 件ずつ送って確かめます。
- ブロードキャストの現行の bind は、送信役が送信元アドレス (インターフェイスの選択のため)、受信役が `INADDR_ANY` です (`api_open_paths_udp.c:798-810`)。MEMBER は 1 つのソケットで両方を満たせません。受信用と送信用のソケットを分ける案と、`INADDR_ANY` に bind して別の手段で送信インターフェイスを選ぶ案を比較します。ソケットを分けると、ソケット数の削減の効果が減ります。
- 未確認: 特定のアドレスに bind したソケットがブロードキャストを受信できるか (Linux と Windows) は確かめていません。実機で確かめます。
- UDP の受信スレッドはサービスに 1 本で、全経路のソケットをまとめて待ちます (`potr_recv_thread.c:142`)。送信スレッドもサービスに 1 本です (`prod/libsrc/porter/thread/potr_send_thread.c:165`)。「送受信ソケットの共用」は、経路ごとに 1 つのソケットを送受信で共用する現行の構成を保てば満たせます。
- `unicast_raw_group` の「受信前でも送信できる」は、現行の `unicast_raw` の送信役と同じです。片方向の UDP の送信 API に、接続状態の検査はありません (`prod/libsrc/porter/api/potr_service_send.c:524-548`)。一方、現行の N:1 のサーバーは、PING を受けてからピアを登録します (`potr_recv_thread.c:338-370`)。設定からピアを先に登録し、送信先のアドレスを設定から決める経路を新しく作ります。
- 証明書方式では、鍵を取得できるまで送信 API が `POTR_ERR_DISCONNECTED` を返します (`potr_service_send.c:507-519`)。「認証が未完了の宛先への送信要求の扱い」は、全員送信で一部の宛先だけ認証が済んでいる場合を含めて決めます。
- 現行では、個別送信の拒否 (マルチキャストとブロードキャスト) に当たる検査がありません。N:1 以外は `peer_id` を読まずに送信します (`potr_service_send.c:729-730`)。

#### 設計前の確認の結果: U-02 から U-04 の UDP の動作 (Linux)

2026-12-19 に、一時ディレクトリの検証プログラム (OS のソケット API を直接使う C のプログラム) を WSL 2 (NAT 構成) で実行した結果です (codex による実行)。Windows の結果は、後の「(Windows)」の節に記録します。

##### 測定の環境

`uname -r` は `6.18.58.1-microsoft-standard-WSL2`、`wslinfo --networking-mode` は `nat` を返しました。`ip addr` では eth0 に BROADCAST と MULTICAST があり、IPv4 は 172.28.209.184/20、ブロードキャストは 172.28.223.255 でした。lo には 127.0.0.1/8 と 10.255.255.254/32 がありました。

`ip route` の結果を示します。

```text
default via 172.28.208.1 dev eth0 proto kernel onlink
172.28.208.0/20 dev eth0 proto kernel scope link src 172.28.209.184
```

`ip route get` では 239.255.47.1 と 255.255.255.255 の送信先インターフェイスはともに eth0 でした。検証プログラム を GCC 8.5.0 でビルドしました。UDP の出力 と TCP の出力 に各試行の結果を保存しました。

UDP は条件ごとにソケットを作り直し、1 件送信しました。表の「両方」は A と B が受信し、「なし」は 1 秒以内にどちらも受信しなかったことを示します。ANY は 0.0.0.0、自局は 172.28.209.184 です。マルチキャストは A と B が eth0 で 239.255.47.1 に参加し、送信側も IP_MULTICAST_IF で eth0 を指定しました。

##### U-02 ユニキャストは片方にだけ届く

A、B の順で同じアドレスとポートに bind し、別の UDP ソケットから送信しました。各行のポートは表の宛先順です。両ソケットとも表に示す再利用オプションだけを有効にしました。

Table: UDP の再利用設定と宛先別の受信ソケット

| ポート | 設定 | bind | 自局宛て | 239.255.47.1 | 172.28.223.255 | 255.255.255.255 |
|---|---|---|---|---|---|---|
| 47000～47003 | SO_REUSEADDR | ANY | B | 両方 | 両方 | 両方 |
| 47004～47007 | SO_REUSEADDR | 自局 | B | なし | なし | なし |
| 47008～47011 | SO_REUSEPORT | ANY | A | 両方 | 両方 | 両方 |
| 47012～47015 | SO_REUSEPORT | 自局 | A | なし | なし | なし |

各条件のユニキャストは 1 件なので、常に同じ側が選ばれるとは判断できません。porter の `api_open_paths_udp.c` は固定ポートで SO_REUSEADDR の設定を試みます。今回の結果から、同じポートへの返信を両ソケットが受け取ることは前提にできません。ポート 0 の自動割り当ては検証対象外です。

##### U-03 Linux では送信元 A の設定が両方への配送を決める

A と B は SO_REUSEADDR を設定し、ANY の同一ポートに bind しました。A が送信元兼受信側、B が受信専用です。IP_MULTICAST_LOOP の既定値は両方とも 1 で、明示した値も getsockopt で確認しました。

Table: A と B の IP_MULTICAST_LOOP の組み合わせ別の受信ソケット

| ポート | A の設定 | B が既定 | B が 0 | B が 1 |
|---|---|---|---|---|
| 47020～47022 | 既定 | 両方 | 両方 | 両方 |
| 47023～47025 | 0 | なし | なし | なし |
| 47026～47028 | 1 | 両方 | 両方 | 両方 |

##### U-04 受信ソケットが 1 つでも自局アドレスでは受信できない

再利用オプションを設定せず、別のソケットから送信しました。送信側で SO_BROADCAST を有効にし、受信側の値は全試行で 0 と確認しました。

Table: bind アドレスとブロードキャストの受信結果

| ポート | bind | 172.28.223.255 | 255.255.255.255 |
|---|---|---|---|
| 47030～47031 | ANY | 受信 | 受信 |
| 47032～47033 | 自局 | 未受信 | 未受信 |

##### 資料との比較と未確認の範囲

- [Linux socket(7)](https://man7.org/linux/man-pages/man7/socket.7.html) は SO_REUSEADDR でも待ち受け中のアドレスを再利用できないと説明しています。U-05 と一致します。SO_REUSEPORT は同じ実効 UID の各ソケットが bind 前に設定し、UDP の受信を分散できます。U-02 では分散の割合を測定していません。
- [Linux ip(7)](https://man7.org/linux/man-pages/man7/ip.7.html) は ANY がすべてのローカル インターフェイスを対象とし、ブロードキャストの送受信に SO_BROADCAST が必要と記載しています。**受信については実測と異なります。** U-02 と U-04 で受信側の値が 0 でも ANY で受信できました。socket (7) はこのオプションを送信の許可として説明しています。[Winsock sendto](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-sendto) も送信側に設定を求めています。Windows の bind 別の受信可否は実測が必要です。
- Linux の [IP_MULTICAST_LOOP(2const)](https://man7.org/linux/man-pages/man2/IP_MULTICAST_LOOP.2const.html) は送信したパケットをローカル ソケットに戻す設定と説明しています。U-03 と一致します。[Microsoft IP Multicast](https://learn.microsoft.com/en-us/windows/win32/winsock/ip-multicast-2) と [IPPROTO_IP socket options](https://learn.microsoft.com/en-us/windows/win32/winsock/ipproto-ip-socket-options) によると、Winsock では受信側に作用し、既定は 1 です。Windows では A が 0、B が 1 なら B のみ、A が 1、B が 0 なら A のみが受信すると予想します。
- [Microsoft の SO_REUSEADDR と SO_EXCLUSIVEADDRUSE](https://learn.microsoft.com/en-us/windows/win32/winsock/using-so-reuseaddr-and-so-exclusiveaddruse) によると、後続の SO_REUSEADDR で使用中のポートに bind できる場合があります。ユーザーや先行側の設定などが成否に影響し、共有後の配送先は一般に不定です。同じインターフェイスとポートで同じグループに参加するマルチキャストは両方に届く例外です。先行側は bind 前に SO_EXCLUSIVEADDRUSE を設定すると競合する bind を防げます。今回の U-05 は SO_REUSEADDR を対象とし、排他設定は資料のみの確認です。

Linux の全条件を実行できました。送受信が同じ WSL 内で完結するため、NAT を越えた物理 LAN や Windows ホストとの配送は確認できません。自局 bind での未受信だけから NAT による遮断とは判断できません。Windows でのビルドと実測は別セッションで行います。

#### 設計前の確認の結果: U-02 から U-04 の UDP の動作 (Windows)

2026-12-19 に、Windows 側のセッションが同じ検証プログラムを Windows 11 Pro for Workstations (10.0.26300、cl 19.50 x64) で実行した結果です。インターフェイスは有線の「イーサネット」(192.168.66.191/24、ブロードキャストは 192.168.66.255) です。実行中に出た Windows Defender ファイアウォールのダイアログでユーザーが許可を選んだため、受信はファイアウォールが許可した状態での結果です。ビルドは `cl /nologo /std:c11 /W4 /O2 /TC probe.c /Fe:probe.exe /link ws2_32.lib` で行いました (`/TC` は後ろの `ws2_32.lib` もソースとして扱うため、`/link` の後ろに置く必要があります)。

Table: Windows での UDP の受信ソケット

| 確認 | 条件 | 自局宛て | 239.255.47.1 | サブネットのブロードキャスト | 255.255.255.255 |
|---|---|---|---|---|---|
| U-02 | 2 つとも SO_REUSEADDR、ANY に bind | A だけ | 両方 | 両方 | 両方 |
| U-02 | 2 つとも SO_REUSEADDR、自局に bind | A だけ | 両方 | 両方 | 両方 |
| U-04 | 1 つ、再利用なし、ANY に bind | - | - | 受信 | 受信 |
| U-04 | 1 つ、再利用なし、自局に bind | - | - | 受信 | 受信 |

U-03 (A が送信元を兼ねる受信、B が受信だけ。どちらも ANY に bind) では、各ソケットが受信するかは、そのソケット自身の `IP_MULTICAST_LOOP` だけで決まりました。A が 0 で B が 1 なら B だけ、A が 1 で B が 0 なら A だけが受信し、両方 0 ならどちらも受信しませんでした。既定は両方 1 です。

###### Linux (WSL) との違い

- U-04: Windows では、自局のアドレスに bind したソケットもブロードキャストを受信しました。Linux (WSL) では受信しませんでした。
- U-02: 自局のアドレスに bind した 2 つのソケットは、Windows ではマルチキャストとブロードキャストを両方とも受信しました。Linux (WSL) ではどちらも受信しませんでした。ユニキャストは、両 OS とも片方だけが受信しました。
- U-03: Linux では送信側の設定が、Windows では受信側の設定が効きました。Microsoft の資料 (受信側に作用する) と一致し、Linux と逆です。
- 未確認: ANY に bind したソケットと、自局のアドレスに bind したソケットを、同じポートで組み合わせた場合の受信は確かめていません。

## BL-004 参加者の識別と接続・切断通知

### 概要とリスク

経路の切り替え、同じ参加者の再起動、新規参加を混同すると、誤った相手への返信や無関係な切断通知が発生します。

### 推奨される対応策

参加者の識別情報とパケット形式、冗長経路との対応、`max_peers`、未登録局の扱い、識別子の再利用条件を決めます。DATA、PING、FIN、タイムアウト、全経路断、再参加による状態遷移と CONNECTED、DISCONNECTED の通知単位を定めます。

### 受け入れ条件案

途中加入、経路の片系断と復旧、同一データの複製、古いセッションの遅延到着、上限超過を検証します。別経路からの複製で参加者数や通知件数が増えず、1 局の離脱が他局に波及しません。

### 着手前の調査

フェーズ分けの案では、決定事項をフェーズ 0、実装をフェーズ 3 から各フェーズで扱います。

- 現行の N:1 のサーバーは、参加者をセッション (`session_id` と開始時刻) だけで識別します (`prod/libsrc/porter/potr_peer_table.c:197-218`)。同じ参加者が再起動すると、別のピアとして登録され、`peer_id` も変わります。古いピアは、タイムアウトか FIN で切断されるまで残ります。「同じ参加者の再起動」を新規参加と区別するには、セッションより上位の識別子 (メンバー ID) が要ります。
- 経路の追加は、現行でも同じピアにまとめられます。ピアは経路ごとの送信先を配列で持ち (`prod/include_internal/porter/potr_context.h:303-308`)、別の経路から届いた同じセッションのパケットは同じピアに入ります。受け入れ条件案の「別経路からの複製で参加者数や通知件数が増えず」は、N:1 の現行の動作が前例です。
- ピアの登録は、未知のセッションから PING が届いたときだけです。未知のセッションの DATA は破棄します (`prod/libsrc/porter/thread/potr_recv_thread.c:338-370`)。上限 (`max_peers`、省略時 1024、`potr_context.h:57`) を超えると登録しません (`potr_peer_table.c:245-261`)。
- 未認証の送信元を登録しない順序は、現行でも守られています。`n1_handle_packet` は、認証の検証を通過してからピアを検索、登録します (`potr_recv_thread.c:300-312`)。遅いピアとして切断したセッションを一定期間受け入れない記録もあります (`potr_context.h:807-810`)。
- パケットのヘッダーは 88 バイトの固定長で、メンバー ID の項目がありません (`prod/include/porter/porter_type.h:341-360`)。「参加者の識別情報とパケット形式」の選択肢は、ヘッダーに項目を足す案、PING のペイロードに足す案、送信元アドレスをメンバー定義と照合する案です。前の 2 つは `POTR_PROTOCOL_VERSION` (現行 5、`prod/include/porter/porter_const.h:109`) の更新と、`docs/protocol.md`、`docs/interop-test.md` の更新を伴います。送信元アドレスの照合は、同じアドレスを持つ参加者を区別できません。
- 接続と切断の通知は、経路の論理接続状態の変化から作ります (`porter_type.h:418-436`)。通知はハンドルごとの通知スレッドから直列に呼ばれます (`prod/libsrc/porter/potr_notify.c:83`)。`potr_peer_disconnect()` は N:1 のサーバー用の公開 API で、GROUP での扱いを決めます (`prod/libsrc/porter/api/potr_peer_disconnect.c`)。
- 未確認: N:1 のピアごとの死活監視と通知の詳細は読んでいません。`prod/libsrc/porter/thread/thread_recv_health.c` (466 行) と `docs/health-check.md` を読みます。
- 未確認: 経路の優先グループとフェールバックが参加者ごとにどう動くかは読んでいません。ピアごとに選択状態を持つこと (`potr_context.h:220`) だけを確認しました。`protocol/path_group.c` を読みます。

#### 設計前の確認の結果: U-09 相手ごとの死活監視と通知

2026-12-19 に、porter のコミット `bd65e49` 時点のソースと文書を読んで確かめた結果です (codex による読解)。根拠のパスは `app/porter` からの相対パスです。「推測」と書いた箇所は事実ではありません。

##### U-09 ピアの登録と接続通知は別の遷移です

###### N:1 サーバーの状態と通知

送信側の監視スレッドは peers_mutex の下で active なピアを巡回します。各ピアのセッション、次の送信通番、経路別受信状態を PING に載せ、宛先が判明した全経路でピアの送信系列を使います。受信スレッドが期限を判定します (prod/libsrc/porter/thread/potr_health_thread.c:788-866、prod/libsrc/porter/thread/potr_recv_thread.c:538-549)。DATA の送信系列も TCP と単一相手 UDP は ctx、N:1 サーバーは peer です (prod/libsrc/porter/thread/potr_send_thread.c:304、prod/libsrc/porter/thread/potr_send_thread.c:696、prod/libsrc/porter/thread/potr_send_thread.c:921)。

Table: N:1 の 1 ピアの遷移

| 遷移 | 契機と処理 | 根拠 |
|---|---|---|
| 未登録 → 登録済み、未接続 | 通常は初回 PING、証明書では相互認証成立。未知の DATA は登録しません。登録だけでは CONNECTED は出ません | prod/libsrc/porter/thread/potr_recv_thread.c:338-399、prod/libsrc/porter/security/certificate.c:396-413 |
| 未接続 → 接続 | 最終受信時刻を全体と経路に記録し、自局の受信状態を NORMAL にします。同じ経路で相手側も NORMAL なら論理接続です。最初の 1 経路で health_alive が 0 から 1 に変わります | prod/libsrc/porter/thread/thread_recv_session.c:231-258、prod/libsrc/porter/potr_path_event.c:173-180、prod/libsrc/porter/potr_path_event.c:272-317 |
| 相手側の状態が未定 → 接続 | 自局側が NORMAL で相手側が UNDEFINED の経路に有効 DATA が来ると相手側を NORMAL と推定します。明示された異常は上書きしません。未接続のままなら配送しません | prod/libsrc/porter/thread/thread_recv_session.c:290-309、prod/libsrc/porter/thread/thread_recv_slot.c:108-115、docs/health-check.md:147 |
| 接続 → 接続または未接続 | 経路ごとの最終受信から期限以上で ABNORMAL とし、学習した宛先を消します。残存経路があれば経路通知だけ、最後の論理経路が失われれば DISCONNECTED も出ます | prod/libsrc/porter/thread/thread_recv_health.c:99-134、prod/libsrc/porter/thread/thread_recv_health.c:454-465、prod/libsrc/porter/potr_path_event.c:281-318 |
| 期限超過 → 未登録 | 同じ走査でピア全体の最終受信も期限以上なら相手側状態を消し、全経路を切断して解放します。先に切断済みなら通知を重ねません | prod/libsrc/porter/thread/thread_recv_health.c:136-154、prod/libsrc/porter/potr_path_event.c:309-318 |
| FIN → 未登録 | 保留対象なら最終データを待ち、確定時に全経路を切断しピアを解放します | prod/libsrc/porter/thread/thread_recv_fin.c:37-81 |
| 状態を変える REJECT、通知容量超過 → 未接続 | 受信セッションを破棄します。遅いピアの強制切断は別で、拒否対象を記録して解放します | docs/health-check.md:149、prod/libsrc/porter/thread/thread_recv_health.c:234-260、prod/libsrc/porter/thread/potr_recv_thread.c:314-336 |

変化した経路を番号順に並べ、全経路の最終状態と peer_id を付けて PATH_CONNECTED または PATH_DISCONNECTED を通知します。その後、論理経路が 0 本かどうかが変わった場合だけ同じ peer_id で CONNECTED または DISCONNECTED を通知します。ほかのピアの接続数は条件に入りません (prod/libsrc/porter/potr_path_event.c:281-319、prod/libsrc/porter/potr_path_event.c:348-357)。

通常の期限走査は監視時間が無効または 0 の場合、非活動、health_alive が 0 のピアを対象にしません。従って一度も接続しないピアの回収はこの走査だけでは保証されません。証明書処理には別の期限判定があります (prod/libsrc/porter/thread/thread_recv_health.c:77-97、prod/libsrc/porter/security/certificate.c:551-562)。

###### 種別による分岐

- 片方向 UDP 6 種では送信役が最後の PING または有効 DATA 送信からの間隔を見て PING を送り、受信役は最初の有効 PING または DATA で接続します。初回 DATA も接続通知が先です。通常 UDP の受信報告は送信役が到達性を知る別の仕組みです (docs/health-check.md:119-128、docs/health-check.md:263-281、prod/libsrc/porter/thread/potr_health_thread.c:913-962)。
- 双方向 UDP 1:1 と N:1 クライアントは単一のサービス状態を使い、N:1 サーバーだけがピアを巡回します。両端で PING を送り、接続中だけ送信できます。監視間隔が 0 では現行の双方向 UDP は接続しません (prod/libsrc/porter/thread/thread_recv_slot.c:57-59、prod/libsrc/porter/thread/thread_recv_slot.c:93-95、prod/libsrc/porter/thread/potr_recv_thread.c:765-805、docs/health-check.md:130-150、docs/health-check.md:171)。
- 片方向 TCP も双方向 TCP も接続後の初期 PING 往復で論理接続し、定期 PING は間隔が正の場合です。全経路喪失または正常終了の FIN 処理で切断を通知します (docs/health-check.md:152-161、prod/libsrc/porter/thread/thread_recv_fin.c:88-113)。

###### GROUP に流用できる処理 (推測)

受信スロット、経路別時刻、状態の差分と通知順は参加者別に使えます。動的な登録と解放は名簿と分離します。例えば B が期限切れでも B の登録アドレスは残し、C の受信窓には触れません。RAW の欠番処理も送信者のスロットに限定します (prod/libsrc/porter/thread/thread_recv_window.c:478-492)。共通宛先の PING には、誰からの受信状態を誰に返すかという指定が必要です。

###### 設計で判断が要る点

- RAW GROUP の接続を片側の有効受信で通知するか、双方向の到達確認を待つか。監視無効時の配送条件をどうするか。
- 個別切断、再起動、鍵の再確立でどの時点まで旧セッションの通知を許すか。未接続のままの状態をいつ回収するか。
- 共通宛先でも相手別に経路通知を出すか。受信報告と PING のどちらで逆方向の状態を伝えるか。

#### 設計前の確認の結果: U-14 経路の優先グループとフェールバック

2026-12-19 に、porter のコミット `bd65e49` 時点のソースと文書を読んで確かめた結果です (codex による読解)。根拠のパスは `app/porter` からの相対パスです。「推測」と書いた箇所は事実ではありません。

##### U-14 経路の選択状態はピア別に持てますが、入力の一部はサービス共通です

###### 現行の選択と切り戻し

ctx と peer の両方に path_group_state があり、callback_mutex で保護します。peer を渡すとピアの状態と論理到達性を使い、NULL ならサービスの状態を使います。経路数、グループ番号、開始時刻、監視間隔、期限、切り戻し時間は共通です。UDP はソケットに加えてピア指定時だけ宛先の有無を確認し、TCP は ctx の経路別接続を見ます。片方向通常 UDP はサービスの受信報告を集約します (prod/include_internal/porter/potr_context.h:220、prod/include_internal/porter/potr_context.h:685、prod/libsrc/porter/protocol/path_group_context.c:36-93)。

Table: 経路の評価結果

| 条件 | 動作 | 根拠 |
|---|---|---|
| 通常時 | 1 から 4 の小さい番号が優先です。欠番を飛ばし、双方向では 1 経路でも論理到達すれば、そのグループ内の利用可能な全経路を選びます | docs/config.md:958、prod/libsrc/porter/protocol/path_group.c:45-75、prod/libsrc/porter/protocol/path_group.c:176-187 |
| RAW、監視間隔または期限が 0 | 利用可能な全経路へ送ります。RAW では設定ファイルの優先グループ指定自体を拒否します | docs/config.md:519、prod/libsrc/porter/protocol/path_group.c:77-87 |
| 片方向 UDP の初回報告前 | 開始から期限までは利用可能な最上位、期限以後は全経路です | prod/libsrc/porter/protocol/path_group.c:77-97 |
| 到達先なし | 双方向 UDP と TCP は disconnected を返し、片方向 UDP は全経路へ送ります。評価関数自体は切断通知を出しません | prod/libsrc/porter/protocol/path_group.c:35-38、prod/libsrc/porter/protocol/path_group.c:109-122 |
| 選択先が不達 | 到達できる最上位へ直ちに変更します。TCP の確定済みグループ変更では送り直しも要求します | prod/libsrc/porter/protocol/path_group.c:124-133 |
| 上位が回復 | 候補が変わると待ち時間を計り直します。待ち時間 0 は監視期限を使います。待機中は data_paths に現用と候補を含め、selected_paths は現用だけです。継続して到達すれば切り戻し、候補が消えれば取り消します | prod/libsrc/porter/protocol/path_group.c:134-172 |

PING、ハンドシェイク、鍵配布、FIN、FIN_ACK は待機経路を含む全経路が対象です (docs/config.md:981)。送信側では通常の TCP と UDP が NULL、N:1 が peer を渡します。受信側の経路変化と再送にも peer を渡す処理があります (prod/libsrc/porter/thread/potr_send_thread.c:498、prod/libsrc/porter/thread/potr_send_thread.c:642、prod/libsrc/porter/thread/potr_send_thread.c:873、prod/libsrc/porter/thread/thread_recv_session.c:258、prod/libsrc/porter/thread/thread_recv_window.c:523)。

###### 参加者別の選択への適用 (推測)

- 通常ユニキャストは既存の評価器とピア別状態を流用できます。A から B は第 1、C は第 2 という選択を、全員送信でも宛先ごとに評価します。種別の直接比較と、経路番号から名簿上の宛先への対応を変更します。
- RAW は名簿の宛先を使って未接続でも全経路を候補とします。N:1 の期限切れで宛先を消す処理をそのまま使うと、監視状態で送信先が失われます。
- TCP は接続、送信ロック、送り直す履歴を相手と経路で引けるようにします。共通宛先では B と C の選択が異なる場合、送出経路の和集合を取るか、送信者単位で集約するかによって複製数と到達範囲が変わります。

###### 設計で判断が要る点

- 経路番号と優先度は全員で共有するか。参加者に存在しない経路と、一時的に不達の経路をどう区別するか。
- 共通宛先で全員に届く単一グループがない場合、何を単位に切り替え、切り戻し、全経路送信を行うか。
- 全員送信の対象確定後に一部の相手だけが不達になった場合、戻り値と個別通知にどう反映するか。

## BL-005 RAW GROUP の送受信と欠番検出

### 概要とリスク

個別送信と全員送信が混在すると、他局宛の通番を欠番と誤認するおそれがあります。RAW でも並べ替えとセッション管理が必要です。

### RAW ユニキャストの共通仕様

`unicast_raw` と `unicast_raw_group` は送信データの到達確認や再送を行わず、到達を保証しません。ヘルス チェックは生存監視と状態通知に使い、相手の生存状態を送信可否の条件にしません。認証や暗号化を使う場合は、送信に必要な認証と鍵の確立が前提です。

### 推奨される対応策

送信通番と受信ウィンドウの管理単位を決めます。既存 RAW のブロッキング送信、欠番時の切断と復帰、圧縮、分割と再構成、フロー制御の適用範囲を明記します。

### 受け入れ条件案

`unicast_raw` と `unicast_raw_group` の両方で、認証と暗号化を無効にし、ヘルス チェックの有効時と無効時に次の動作を確認します。

- 相手の起動前でも、初回受信や接続確立を待たずに設定先へ DATA を送出します。
- 相手の停止後も同じ宛先へ送信できます。ヘルス チェック有効時は、監視側で切断通知を確認した後も送信できることを確認します。
- DATA を意図的に破棄しても、送信 API は到達確認を待たず、porter は失われた DATA を再送しません。

`unicast_raw_group` で A から B、C、B、全員の順で送信し、損失がなければ B に 3 件、C に 2 件が届き、誤切断がありません。欠番、重複、順序逆転を注入し、再送要求が出ず、対象送信者だけに所定の通知が出ます。

### 着手前の調査

フェーズ分けの案では、フェーズ 3 で扱います。最初に実装する GROUP の候補です。

- 「RAW でも並べ替えとセッション管理が必要」は、ソースで裏付けが取れました。RAW の受信は、受信ウィンドウが満杯になった場合と、欠番の待機期限を超えた場合を切断として扱い、次に届いたパケットからセッションを再開します (`prod/libsrc/porter/thread/thread_recv_window.c:77-90`、`392-404`、`478-492`)。RAW は NACK を送らず、REJECT も処理しません (`thread_recv_window.c:256-259`、`354-357`)。
- この処理は受信スロットの単位で動きます。受信スロットは、コンテキストの状態とピアの状態のどちらも指せる構造です (`prod/libsrc/porter/thread/thread_recv_slot.h`、`thread_recv_slot.c:30`、`66`)。送信者ごとにスロットを分ければ、受け入れ条件案の「対象送信者だけに所定の通知」を既存の処理で満たせます。
- 「他局宛の通番を欠番と誤認するおそれ」への対策は、現行の N:1 のサーバーの方式が使えます。ピアごとに自セッションと送信ウィンドウを持ち、宛先ごとに別の系列で採番します (`prod/libsrc/porter/potr_peer_table.c:289-307`、`422-440`)。
- 現行の RAW の送信役は、受信したパケットを DATA の処理に渡しません。`sender_handle_packet` が先頭で終了します (`prod/libsrc/porter/thread/potr_recv_thread.c:431-434`)。RAW の種別を片方向と見なす判定 (`is_oneway_udp_type`、`prod/include_internal/porter/potr_context.h:97-102`) も、RAW の GROUP を足すときに見直します。この判定は 10 ファイルの 17 か所で使われています。
- RAW の送信は、指定によらずブロッキング送信になります (`prod/libsrc/porter/api/potr_service_send.c:550-554`)。「既存 RAW のブロッキング送信」は、この動作を指します。全員送信では、宛先ごとの登録を順に行うため、1 人分の待ちが残りの宛先の登録を遅らせます。
- フロー制御は、RAW では無効です (`prod/libsrc/porter/potr_flow_control.c:208`)。RAW の経路の優先グループは 1 だけを受け付けます (`prod/libsrc/porter/protocol/config_check.c:408`)。
- 受け入れ条件案の「監視側で切断通知を確認」は、現行の `unicast_raw` では受信役だけが対象です。送信役はコールバックを登録できないためです (`prod/libsrc/porter/api/potr_service_open.c:158-168`)。`unicast_raw` の送信役にも通知するかを BL-001 で決めます。
- 受け入れ条件案の「A から B、C、B、全員の順で送信し、B に 3 件、C に 2 件」は、宛先ごとの採番を前提にした件数です。照合の結果、件数に誤りはありません。

## BL-006 通常 UDP GROUP の再送とフロー制御

### 概要とリスク

同じ通番を複数局が使用するため、欠番の送信者を誤ると回復できません。複数局の NACK の集中や遅い受信者による送信停滞も起こり得ます。

### 推奨される対応策

送信履歴、返送先経路、NACK の重複抑制、要求局限定と全体再送の選択、REJECT の影響範囲を決めます。受信報告、抑制と再開の単位、優先経路、接続確立前の送信可否を配送方式別に定めます。

### 受け入れ条件案

C が A の通番 2 だけを失った場合に A へ要求し、B の通番 2 で補完しません。再送不能、複数局の同時欠番、受信遅延と回復を試し、通知先、重複配送、他局の送信継続を確認します。

### 着手前の調査

フェーズ分けの案では、フェーズ 5 で扱います。`unicast_group` を先に、`multicast_group` と `broadcast_group` を後に実装する案です。

- `unicast_group` は、現行の N:1 のサーバーが原型になります。ピアごとに、送信ウィンドウ (再送用の履歴)、受信ウィンドウ、NACK の重複抑制、並べ替えの待機、フロー制御の状態を持ちます (`prod/include_internal/porter/potr_context.h:211-309`)。受け入れ条件案の「C が A の通番 2 だけを失った場合に A へ要求し、B の通番 2 で補完しません」は、ピアごとのウィンドウで満たせます。
- `multicast_group` と `broadcast_group` には、原型がありません。現行の 1:N は、送信者が 1 人である前提です。送信側は送信ウィンドウを 1 つ持ち、受信者ごとの受信報告とリプレイの記録を `receivers` の表に持ちます (`potr_context.h:638`、`684`、`prod/include_internal/porter/protocol/receiver_report.h:20-40`)。受信側の NACK の返送先は、採用した 1 人の送信者です。N:N では、受信側が送信元ごとに欠番を追跡し、NACK を欠番の送信元に返す処理が新しく要ります。
- NACK の重複抑制は、経路数の 2 倍のスロットを持つリングです (`potr_context.h:192`、`284-285`)。複数の受信者から同じ通番の NACK が集中する場合の抑制が、この大きさで足りるかを確認します。マルチキャストとブロードキャストの通常モードには、NACK を分散させる仕組みがあります (`docs/config.md` の「マルチキャスト/ブロードキャスト通常モードでの NACK 分散」)。
- フロー制御は、種別ごとに別の仕組みを持ちます。片方向の 1:1、片方向の 1:N (監視対象の受信者と除外)、双方向の 1:1、N:1 (遅いピアの切断と受け入れ拒否) です。設定項目の適用先も種別ごとに分かれています (`prod/libsrc/porter/protocol/config_schema.c:39-45`)。`unicast_group` は N:1 の仕組み、`multicast_group` と `broadcast_group` は 1:N の仕組みを、全員が送信側と受信側を兼ねる形で使う案が出発点です。
- 「遅い受信者による送信停滞」への現行の対策は、N:1 のサーバーにあります。送信スレッドは、止まっているピア宛のエントリを保留して、ほかのピア宛を先に送ります (`prod/libsrc/porter/thread/potr_send_thread.c:1248`、`1377`)。全体を妨げる遅いピアは切断し、一定期間は受け入れません (`potr_context.h:807-810`)。
- 「接続確立前の送信可否」の現行の動作は、種別で違います。`unicast_bidir` は接続前の送信を `POTR_ERR_DISCONNECTED` で拒否します (`prod/libsrc/porter/api/potr_service_send.c:541-548`)。片方向の `unicast`、`multicast`、`broadcast` は拒否しません。
- 未確認: フロー制御の処理 (`prod/libsrc/porter/potr_flow_control.c`、4,002 行) は、種別の分岐の位置 (30 か所) を数えただけで、処理は読んでいません。この課題に着手する前に、分岐ごとの動作を読み、GROUP の各種別がどの分岐を通るかを表にします。この課題の中で、最も不確かさが大きい部分です。

## BL-007 認証と暗号化の状態管理

### 概要とリスク

同じ鍵を使う複数局、送信先別の採番、再起動の前後でノンスが重複する危険があります。未認証の送信元を登録すると参加者枠を消費します。

### 推奨される対応策

[既存の暗号化処理](../../../prod/libsrc/porter/protocol/packet_seal.c) を確認し、鍵の共有範囲、セッションと送信カウンターの管理、証明書交換の返送先を定めます。参加者の仮識別、認証、正式登録、リプレイ検査の順序と冗長経路間の状態共有を決めます。

### 受け入れ条件案

同一鍵でノンスが重複しない根拠を示し、同時送信、再起動、再送で確認します。認証失敗で参加者枠を消費せず、別経路の複製や旧セッションの再送を新規データとして通知しません。

### 着手前の調査

フェーズ分けの案では、方針をフェーズ 0 で決め、実装は各フェーズで扱います。

- ノンスは 12 バイトで、`session_id` の 4 バイトと `tx_counter` の 8 バイトです (`prod/libsrc/porter/protocol/packet_seal.c:27-37`、`144-145`)。セッションの開始時刻は含みません。`session_id` は、サービスを開くたびに乱数で決めます (`prod/libsrc/porter/api/potr_service_open.c:119`)。N:1 のサーバーは、ピアごとにも乱数で決めます (`prod/libsrc/porter/potr_peer_table.c:422-440`)。`tx_counter` はセッションごとに 0 から始まり、送出ごとに 1 増えます (`docs/security-review.md:25`)。
- 1 つのセッションの中では、ノンスは重複しません。重複し得るのは、同じ鍵を使う 2 つのセッションの `session_id` が偶然一致した場合です。事前共有鍵方式では全参加者が同じ鍵を使うため、セッションの数を k とすると、一致する確率はおよそ `k × (k - 1) / 2^33` です。例えば 10 人が宛先ごとにセッションを持つと k は 90 で、確率は約 100 万分の 1 です。再起動のたびにセッションが増えます。この確率は定義からの試算です。受け入れ条件案の「同一鍵でノンスが重複しない根拠」を示すには、確率で許容するか、セッション ID の一致を起こさない構成 (メンバー ID をノンスか鍵の導出に含めるなど) にするかを決めます。後者はパケット形式か鍵の導出の変更を伴います。
- 宛先ごとにセッションを分ける現行の N:1 の方式は、宛先ごとの採番でカウンターが重複しない点で、「送信先別の採番」の危険をすでに避けています。
- リプレイの検査は、送信元のセッションごとの記録で行います (`prod/include_internal/porter/protocol/packet_seal.h:43-52`)。N:1 ではピアごと、片方向の送信役では `receivers` の表の要素ごとに持ちます。「冗長経路間の状態共有」は、同じセッションの記録を経路の間で共有する現行の構成が前例です。
- 未認証の送信元が参加者枠を消費しない順序は、N:1 の現行の動作が前例です。認証の検証を通過してからピアを登録します (`prod/libsrc/porter/thread/potr_recv_thread.c:300-312`)。
- 証明書方式は、方向別の鍵と相互認証の状態をコンテキストとピアの両方に持ちます (`prod/include_internal/porter/potr_context.h:216`、`680`)。一対多では、セッション全体で共用するグループ鍵を使います (`potr_context.h:562-563`、`prod/libsrc/porter/security/certificate.c:156`)。
- 未確認: 証明書方式の鍵の範囲が N:N でどうなるかは読み切れていません。`security/certificate.c` (1,518 行) と `security/potr_auth.c` (1,663 行) は読んでいません。`certificate.c` には、旧双方向 3 種と `is_multi_peer` を参照する行が 14 行あります。両ファイルと `docs/security-review.md` を読み、鍵を共有する範囲とノンスの系列を表にします。

#### 設計前の確認の結果: U-08 証明書方式の鍵の範囲とノンス

2026-12-19 に、porter のコミット `bd65e49` 時点のソースと文書を読んで確かめた結果です (codex による読解)。根拠のパスは `app/porter` からの相対パスです。「推測」と書いた箇所は事実ではありません。

##### U-08 鍵の共有範囲と送出通番の管理単位は異なります

###### 現行の 10 種

暗号化が有効な場合を示します。PSK はサービス設定の encrypt_key を両方向で直接使います。証明書方式では HANDSHAKE 自体を porter の GCM 処理から外します (prod/libsrc/porter/protocol/packet_seal.c:176-196)。DTLS 1.2 または TLS 1.3 の確立後、両端の識別情報 (秒、セッション ID、ナノ秒) をクライアント、サーバーの順に並べ、EXPORTER-porter-v2 で各方向 32 バイトを取り出します (prod/libsrc/porter/security/potr_auth.c:528-562、prod/libsrc/porter/security/potr_auth.c:1490-1494、prod/libsrc/porter/security/certificate.c:356、prod/libsrc/porter/security/certificate.c:1003-1036)。

表の「端別」は各端の ctx の送信系列、「ピア別」はサーバー側で相手ごとに持つ送信系列です。「共通送信」は送信役の 1 系列と各受信役の戻りの独立系列です。系列は送信した場合にだけ進みます。鍵の種類と系列数は一致しません (prod/libsrc/porter/security/certificate.c:597-648、prod/libsrc/porter/security/certificate.c:1064-1081、prod/libsrc/porter/thread/potr_health_thread.c:811-851)。

Table: 現行の通信種別ごとの鍵とノンス系列

| 通信種別 | PSK の共有者 | 証明書方式の鍵 | ノンス系列 (両方式) |
|---|---|---|---|
| unicast_raw | 両端 | 相手別、方向別 | 端別 |
| multicast_raw | 送信役と全受信役 | 送信役の共通鍵と個別鍵 | 共通送信 |
| broadcast_raw | 送信役と全受信役 | 送信役の共通鍵と個別鍵 | 共通送信 |
| unicast | 両端 | 相手別、方向別 | 端別 |
| multicast | 送信役と全受信役 | 送信役の共通鍵と個別鍵 | 共通送信 |
| broadcast | 送信役と全受信役 | 送信役の共通鍵と個別鍵 | 共通送信 |
| unicast_bidir | 両端 | 相手別、方向別 | 端別 |
| unicast_bidir_n1 | サーバーと全クライアント | クライアント別、方向別 | サーバーはピア別、各クライアントは端別 |
| tcp | 両端 | 相手別、方向別 | 端別、経路間で共有 |
| tcp_bidir | 両端 | 相手別、方向別 | 端別、経路間で共有 |

一対多は RAW も基本種別に戻して判定します。送信役が乱数で作った鍵を認証後に相手別の KEY で渡します。送信役発の DATA、PING、REJECT、FIN、FLOW_CONTROL は共通鍵、逆向きの報告や NACK は個別鍵です。文書が例示する DATA と PING より適用範囲が広く、鍵を持つ受信役による送信者の偽装は防ぎません (prod/libsrc/porter/security/certificate.c:154-161、prod/libsrc/porter/security/certificate.c:299-306、prod/libsrc/porter/security/certificate.c:383-386、prod/libsrc/porter/security/certificate.c:625-648、prod/libsrc/porter/security/certificate.c:879-883、docs/security-review.md:62)。

ノンスはネットワーク順の session_id 4 バイトと tx_counter 8 バイトです。カウンターは 0 から始まり、経路複製、再送、制御を含む封入ごとに原子的に進め、上限で停止します。DATA の通番、時刻、サービス、経路、相手 ID はノンスに入りません (prod/libsrc/porter/protocol/packet_seal.c:52、prod/libsrc/porter/protocol/packet_seal.c:91-108、prod/libsrc/porter/protocol/packet_seal.c:142-147、docs/security-review.md:24-25)。

**重複条件。** 同じ鍵で ID とカウンターがともに一致した場合です。ID は乱数です (prod/libsrc/porter/api/potr_service_open.c:119、prod/libsrc/porter/potr_peer_table.c:426、prod/libsrc/porter/security/certificate.c:956-960)。文書の非重複の説明は単一の送信系列内で成り立ちます。PSK を再利用した両端、再起動前後、別サービス、一対多の戻り、N:1 のピア間に共通の採番器はありません。証明書の方向鍵が異なれば同じ数値でも同一鍵での重複には該当しません。共通鍵で各宛先が同じ ID から別々に採番を始める設計は重複します。実際の衝突を観測したものではありません。

###### 認証と登録の順序

- N:1 の通常パケットは認証、セッション検索、拒否判定、未知の PING に限ったピア作成と受信窓初期化、リプレイ検査、配送の順です。未知の DATA は破棄します。PSK の検証失敗はピアを消費しません。暗号無効時には鍵の所持確認はありません (prod/libsrc/porter/thread/potr_recv_thread.c:301-404、prod/libsrc/porter/thread/thread_recv_validate.c:50-78)。
- 証明書の HANDSHAKE と KEY はこの分岐より先です。N:1 サーバーと片方向 UDP 送信役は未知の HANDSHAKE に対して receivers に仮の状態を確保します。max_peers または既定値までで、満杯なら非活動かつ再利用時期に達した枠を探します。KEY だけでは新設しません。認証前にもこの表の容量と認証処理用の資源を使います (prod/libsrc/porter/thread/potr_recv_thread.c:759-779、prod/libsrc/porter/security/certificate.c:217、prod/libsrc/porter/security/certificate.c:263-293、prod/libsrc/porter/security/certificate.c:1292-1354)。
- N:1 の本ピアは established 後に作成し、送信系列と証明書状態を移します。従って初回 PING より先に存在し得ます。認証前の仮状態、認証済みのピア、論理接続は別です。単一相手の通常受信でも認証後にリプレイ検査と配送を行います (prod/libsrc/porter/security/certificate.c:378-413、prod/libsrc/porter/thread/potr_recv_thread.c:772-805、prod/libsrc/porter/thread/potr_recv_thread.c:921-945)。

###### N:N への適用 (推測)

LADR-010 は全種別の PSK をセッションごとに導出し、メンバー ID 追加と同じ機会に版を上げ、証明書を各 GROUP と同時に実装すると決めています (docs/prompts/current/261219-porter-service-reorganization-lightadr.md:188-190、docs/prompts/current/261219-porter-service-reorganization-lightadr.md:302-304)。

- ユニキャストと TCP では、N 人全員が相互に送る場合、各局に送信 N−1 系列、受信 N−1 系列を持たせます。個別送信と全員送信は同じ宛先の系列を共有します。証明書は各組の方向鍵を使えます。PSK の導出では同一の自局セッションから複数の独立カウンターを作る場合にも宛先を区別する必要があります。
- マルチキャストとブロードキャストでは各局に共通宛先への送信 1 系列、受信は送信者別に N−1 系列を持たせます。証明書の共通鍵は送信者ごとに生成、配布、更新し、戻りは相手別の方向鍵とします。PSK も共通送信について全受信者が同じ送信者の鍵を導出できる必要があります。現行の ctx の group_key 1 個では自局と全相手を区別できません (docs/prompts/current/261218-porter-service-reorganization-advisory.md:194-206、prod/libsrc/porter/security/certificate.c:305、prod/libsrc/porter/security/certificate.c:635)。
- cplat 公開ヘッダーと porter の prod を HKDF、KDF、HMAC、derive_key などで検索した範囲に、PSK とセッション情報を受け取る汎用の鍵導出関数は見当たりません。cplat_passphrase_to_key は語句の SHA-256 変換で、既存の exporter は確立済み接続を要求します (../cplat/prod/include/cplat/crypto/crypto.h:90-144、docs/security-review.md:54、prod/libsrc/porter/security/potr_auth.c:542-551)。両 OS で使える HKDF の提供先を決める必要があります。

###### 設計で判断が要る点

- PSK の導出入力に版、サービス、送信元、宛先または共通宛先、再起動を識別する値をどう含めるか。鍵とカウンターをいつ同時に更新するか。
- unicast_raw_group では MEMBER 同士のどちらが DTLS を開始するか。現行の役割判定 (prod/libsrc/porter/security/certificate.c:885-893) を置き換え、同時開始、再試行、複数経路の重複をどう扱うか。
- 名簿上の ID とアドレスに証明書名または登録証明書をどう対応させるか。認証中の枠の上限、期限、再認証中の旧状態の扱いをどう定めるか。
- RAW は未検出でも全員が対象ですが、証明書の鍵は必要です。1 人だけ鍵が未確立のときの全員送信の成否、待機、部分送信、個別切断後の鍵の寿命をどう定めるか。キュー不足時の全件拒否とは別の条件です (docs/prompts/current/261218-porter-service-reorganization-advisory.md:78-84、docs/prompts/current/261219-porter-service-reorganization-lightadr.md:244-246)。

## BL-008 TCP GROUP のフルメッシュ接続と全員送信・個別送信

### 確定仕様

`tcp_group` (`POTR_TYPE_TCP_GROUP`) の全参加者が MEMBER として共通のポート番号で待ち受けます。各局は同じメンバー定義を読み、自局のメンバー ID を指定します。porter は ID を数値で比較し、小さい側から大きい側へ接続します。送信元はエフェメラル ポートです。利用者は CONNECT と LISTEN を指定しません。

各組が経路ごとに 1 本の双方向 TCP 接続を持ちます。接続開始側が初回接続の失敗時と切断時に再試行します。待ち受けスレッドは接続後の処理を別スレッドに引き渡し、ほかの参加者からの接続を受け付けます。

`POTR_PEER_ALL` を指定すると、BL-001 の共通仕様に従い、接続済みの各参加者へ直接送信します。個別送信では相手の `peer_id` を指定します。受信、接続、切断の通知で相手を識別できるようにします。

### 実装上の課題

- 接続時にサービス、メンバー ID、経路、セッション、認証情報を照合する手順を定めます。送信元ポートに依存せず、自局への接続や同じ組の同一経路での二重接続を防ぎます。
- 再試行の間隔、設定不一致時の扱い、同一ホストで共通ポートを使う際のアドレスと bind の制約を定めます。
- 待ち受けソケットと受け付けた接続の寿命を分けます。処理スレッドの割り当て、同時接続上限、接続元制限、認証、タイムアウト、上限超過やスレッド起動失敗時の解放手順を定めます。
- 加入者ごとにセッションと経路を管理し、各接続の受信途中のフレームを分離します。再接続時に古い接続の DATA や PING が新しい状態を更新しないようにします。
- 送信先の検索と切断が競合したときの戻り値、送信待ちデータの扱い、識別子の再利用条件を定めます。遅い加入者への送信待ちでほかの加入者の処理を止めないようにします。
- サービス終了時は新規受付と再試行を停止し、接続処理の終了を待ってから共有資源を解放します。待ち受け中、受信待ち、再接続中の各状態で終了できるようにします。

### 受け入れ条件

A、B、C のメンバー ID を順に 1、2、3 とし、共通ポートを 12345 とします。

1. 全局が 12345 で待ち受けます。1 経路では A から B、A から C、B から C へエフェメラル ポートから接続し、計 3 本の接続を確立します。定義順を入れ替え、B、C、A の順に起動しても結果は同じです。ID 2 と 10 の組では 2 から 10 へ接続します。
2. 3 者間の全 6 方向で個別送信し、指定した相手にだけ送信者を識別できる通知が届きます。A の停止中も B と C が直接送受信できます。
3. B を再起動すると A が B に、B が C に再接続し、A と C は既存の接続で通信を継続します。冗長経路を追加しても同じ相手を二重に登録しません。
4. A が `POTR_PEER_ALL` で送信すると、冗長経路があっても B、C に各 1 件、A に 0 件の通知が届きます。C の停止中は B だけに届き、C の再接続時に過去のデータは届きません。
5. `POTR_PEER_NA`、未知の識別子、離脱済みの相手を指定した送信は失敗し、ほかの参加者への通知は 0 件です。
6. C の受信を止めて A から C への送信が滞っても、A と B は双方向の送受信を完了できます。C の再接続後に旧接続の DATA と PING を受信処理に渡しても、誤通知や死活監視時刻の更新、接続状態の変化がありません。
7. 受付や再試行と終了が競合しても、ソケットや処理スレッドが残りません。片方向 TCP の送受信制限も維持します。

### 着手前の調査

フェーズ分けの案では、フェーズ 6 で扱います。フェーズ 2 の後であれば、UDP のフェーズと独立に進められます。

- 現行の TCP は、相手が 1 人である前提です。接続中のソケット、接続の世代、送信の排他、PING の最終受信時刻、先読みバッファー、スレッドの引数は、経路の数を要素数とする配列です (`prod/include_internal/porter/potr_context.h:818-917`)。受信ウィンドウ、断片の結合バッファー、相手セッション、FIN_ACK の待機状態、受け入れたセッションは、コンテキストに 1 組です (`potr_context.h:641`、`745-749`、`728-730`、`781-787`、`899-901`)。TCP にはピア表がありません。これらを参加者ごとに持つ構造への作り替えが、この課題の中心です。
- 現行の待ち受けは、確定仕様の「待ち受けスレッドは接続後の処理を別スレッドに引き渡し」を満たしません。`receiver_accept_loop` は経路ごとに 1 本のスレッドで、接続を 1 本受け付けると、その接続の受信スレッドが終わるまで待ってから次の `accept` に進みます (`prod/libsrc/porter/thread/potr_connect_thread.c:755`、`1079-1085`)。
- 現行の接続方向は役割で決まります。SENDER が接続を開始し (`sender_connect_loop`、`potr_connect_thread.c:495`)、RECEIVER が待ち受けます (`receiver_accept_loop`、690 行)。待ち受けソケットを作るのは RECEIVER だけです (`prod/libsrc/porter/api/api_open_paths_tcp.c:50-86`)。MEMBER は、待ち受けと、自局より ID が大きい相手の数だけの接続開始を、両方行います。
- 新しいセッションを採用すると、他経路の接続に閉じる要求を出し、接続の状態を初期化します (`potr_connect_thread.c:997-1031`)。この処理を参加者の単位に限定しないと、別の参加者の接続で、先に接続した参加者の通信が切れます。
- 受信時のセッション照合は、役割が RECEIVER の場合だけ行います (`prod/libsrc/porter/thread/potr_recv_thread.c:932-938`)。受け入れ条件 6 の「旧接続の DATA と PING を受信処理に渡しても状態が変化しない」は、接続の世代番号 (`potr_context.h:827-833`) と、この照合を参加者ごとに行うことで満たします。
- 接続相手のメンバー ID を決める手掛かりは、現行では接続元のアドレスとポートの絞り込み (`prod/libsrc/porter/thread/thread_connect_prepare.c:307-320`) と、最初の 1 パケットの先読み (`potr_connect_thread.c:851-965`) です。送信元はエフェメラル ポートなので、ポートは使えません。アドレスの照合か、最初のパケットへのメンバー ID の追加かを、BL-004 と合わせて決めます。
- 送信スレッドはサービスに 1 本で、TCP の書き込みを順に行います (`prod/libsrc/porter/thread/potr_send_thread.c:265`、`363`、`481`)。受け入れ条件 6 の「C への送信が滞っても A と B は送受信を完了」は、このままでは満たせません。参加者ごとに送信を分けるか、書き込みを待たない形にします。UDP の N:1 の保留の仕組み (`potr_send_thread.c:1248`、`1377`) が参考になります。
- 現行のスレッドは、接続管理が経路ごとに 1 本、受信とヘルス チェックが接続中の経路ごとに各 1 本です (`potr_connect_thread.c:105`、`potr_recv_thread.c:219`、`prod/libsrc/porter/thread/potr_health_thread.c:244`)。この構成のまま相手を N - 1 人にすると、1 経路あたり `2 × (N - 1)` 本に、接続管理のスレッドが加わります。10 人なら各局で 18 本以上です。スレッドをまとめる設計を BL-010 と合わせて決めます。
- 待ち受けの待ち行列の長さは `CPLAT_SOCKET_BACKLOG_DEFAULT` です (`api_open_paths_tcp.c:206`)。待ち受けソケットには `SO_REUSEADDR` を設定しています (`api_open_paths_tcp.c:192-193`)。
- 未確認: Windows で、`SO_REUSEADDR` を設定した待ち受けソケットと同じポートに、別のプロセスが bind できるかは確かめていません。「同一ホストで共通ポートを使う際のアドレスと bind の制約」を決める前に、Windows で 2 つのプロセスから待ち受けを試します。
- 未確認: サービス終了と FIN の処理が、相手が複数の TCP でどう変わるかは読んでいません。`prod/libsrc/porter/api/potr_service_close.c` (569 行)、`thread/thread_recv_fin.c`、`docs/fin-ordering.md`、`docs/sequence-tcp.md` を読みます。
- 片方向の `tcp` を、相手が 1 人の特別な場合として同じ構造に載せ替えるかどうかを、設計で決めます。載せ替えないと、TCP の処理が 2 系統になります。
- 関連する単体テストは `potrConnectThreadTest`、`potrConnectedThreadsTest`、`threadConnectPrepareTest`、`apiOpenPathsTcpTest`、`potrServiceCloseTest` です。

#### 設計前の確認の結果: U-05 TCP の待ち受けの SO_REUSEADDR (Linux)

2026-12-19 に、一時ディレクトリの検証プログラム (OS のソケット API を直接使う C のプログラム) を WSL 2 (NAT 構成) で実行した結果です (codex による実行)。Windows の結果は、後の「(Windows)」の節に記録します。

##### U-05 先行プロセスの待ち受け中は後続の bind が失敗

同じユーザーの別プロセスで 0.0.0.0 の TCP 47040 を使用しました。先行プロセスの listen 成功を確認し、待ち受け中に後続の 2 プロセスを順に起動しました。

Table: TCP の待ち受けと後続プロセスの bind 結果

| 役割 | PID | SO_REUSEADDR | bind | listen |
|---|---|---|---|---|
| 先行 | 1317682 | 有効 | 成功 | 成功 |
| 後続 1 | 1317683 | 既定 | 失敗 (98、EADDRINUSE) | 未実行 |
| 後続 2 | 1317684 | 有効 | 失敗 (98、EADDRINUSE) | 未実行 |

#### 設計前の確認の結果: U-05 TCP の待ち受けの SO_REUSEADDR (Windows)

U-02 から U-04 と同じ環境です。先行のプロセスが SO_REUSEADDR を付けて 0.0.0.0 の TCP 47040 番で待ち受けている間に、後続のプロセスを起動しました。

Table: Windows での TCP の待ち受けと後続のプロセスの bind

| 役割 | SO_REUSEADDR | bind | listen |
|---|---|---|---|
| 先行 | 有効 | 成功 | 成功 |
| 後続 1 | 既定 | 失敗 (10048、WSAEADDRINUSE) | 未実行 |
| 後続 2 | 有効 | 成功 | 成功 |

Linux では、後続 2 も EADDRINUSE で失敗しました。Windows では、SO_REUSEADDR を付けた別のプロセスが、待ち受け中のポートを奪えます。Microsoft の資料 (先行側が SO_EXCLUSIVEADDRUSE を設定すると防げる) と一致します。

## BL-009 旧双方向 UDP 2 種と TCP の移行

### 概要とリスク

旧 `tcp_bidir` (`POTR_TYPE_TCP_BIDIR`、10) の利用者は、共通のメンバー定義と自局 ID の指定に加え、個別送信では相手の `peer_id`、全員送信では `POTR_PEER_ALL` を指定する呼び出しへの移行が必要です。

現行 UDP N:1 は未知の端末を動的に受け入れ、接続元の自動選択ポートも扱えます。全局固定ポートと静的な名簿だけでは同一ホストの複数端末などを移行できない場合があります。

### 推奨される対応策

TCP では SENDER と RECEIVER の両方を MEMBER に移し、両端が同じポートで待ち受け、ID の小さい側から自動接続する設定例を用意します。両端の待ち受けアドレスと通信許可の確認事項を示します。個別送信と全員送信のコード例を示します。旧設定名、列挙子、値 10 の扱いと、旧設定を読み込んだ場合の期待結果を決めます。

UDP では 1:1 と N:1 の構成例を `unicast_group` に書き換えます。動的受け入れ、端末間の直接通信の制限、送信元フィルター、個別切断、送信元ポートの差を整理し、代替構成と制約を明示します。旧番号の予約と新規の番号の割り当ては候補です。新設する双方向は 7 種なので、11～16 の 6 個で足りるのは `tcp_group` が値 10 を引き継ぐ場合だけです。値 10 を欠番にする場合は 11～17 を使います。設定の型マスク、列挙値の範囲判定、旧設定と新旧パケットの混在時の扱いを決めます。

### 受け入れ条件案

TCP では旧設定と値 10 を直接指定した場合の動作をそれぞれ合意内容と照合します。移行例に沿って両端を再コンパイルし、接続、個別送信と全員送信、再接続後の返信を確認します。

UDP では旧テストを移行し、1:1 の相互通信と N:1 の端末別返信、全端末配送、再接続を確認します。旧名称と旧数値が別のサービスとして誤動作せず、利用者が移行例に従い修正、再コンパイルできます。

### 着手前の調査

フェーズ分けの案では、UDP の 2 種をフェーズ 5、TCP をフェーズ 6 で扱います。旧種別の実装と分岐は、移行したテストで代替の動作を確認してから削除します。

- 「現行 UDP N:1 は未知の端末を動的に受け入れ、接続元の自動選択ポートも扱えます」は、ソースで裏付けが取れました。N:1 のサーバーは、未知のセッションから PING が届くとピアを登録します (`prod/libsrc/porter/thread/potr_recv_thread.c:338-370`)。送信元の検査は、`src_port` の指定があればポートだけで絞り、なければすべて許可します (`prod/libsrc/porter/thread/thread_recv_validate.c:117-130`)。クライアント側の `unicast_bidir` は、`src_port` が 0 ならエフェメラル ポートで bind します (`prod/include/porter/porter_type.h:59-68` の説明)。
- 旧 `unicast_bidir` の受信役は、`src_addr` を省略すると、最初の受信から送信役のアドレスとポートを学習します (`prod/libsrc/porter/api/api_open_paths_udp.c:263-300`、`prod/libsrc/porter/thread/thread_recv_session.c:314-351`)。全局が固定ポートと静的な名簿を使う GROUP では、この動作の代替がありません。動的な受け入れを `unicast_group` に残すかどうかが、移行できる範囲を決めます。
- 旧 3 種の出現数です。ライブラリでは、`POTR_TYPE_UNICAST_BIDIR` が 20 ファイルの 54 か所、`POTR_TYPE_UNICAST_BIDIR_N1` が 14 ファイルの 29 か所、`POTR_TYPE_TCP_BIDIR` が 15 ファイルの 32 か所です。テストでは、順に 23 ファイルの 86 か所、23 ファイルの 48 か所、20 ファイルの 43 か所です。`is_multi_peer` はライブラリの 14 ファイルの 62 か所、テストの 14 ファイルの 55 か所です。コメントを含む出現数です。
- 旧 3 種または `is_multi_peer` を参照するテストは、31 ディレクトリにあります。結合テストは `test/src/integration/porterSendRecvTest` (5 ファイル)、`certificateTest` (3 ファイル)、`configFileLoadTest` です。
- 旧名称を含む正本の文書は 16 ファイルです。一覧はアドバイザリの「変更の勘所」に示します。`docs/sequence-bidir.md` は、旧 `unicast_bidir` のシーケンスを説明する文書で、書き直しか削除の対象です。
- 旧名称を含むコマンドと設定は、`prod/src/cmd/porter-test/porter-test.c`、`prod/src/cmd/porter-bench/porter-bench.cc`、`prod/sample-config/porter-services.jsonc` です。`porter-test` は役割を `sender` と `receiver` の 2 値で受け取ります (`porter-test.c:25`、`516`、`648`)。
- 「旧設定を読み込んだ場合の期待結果」の現行の入口は、種別の名前の表です (`prod/libsrc/porter/protocol/config_schema.c:411-420`)。表から名前を外すと、未知の値として `POTR_CONFIG_ISSUE_INVALID_VALUE` になります。移行の案内を出すなら、旧名称を表に残して専用の誤りにする案があります。
- 「旧数値が別のサービスとして誤動作せず」を満たすには、7、8 を欠番として残し、範囲の比較 (BL-001 の調査に挙げた 3 か所) を個別の値の検査に変えます。値 10 を `tcp_group` が引き継ぐと、旧 `tcp_bidir` を値で直接指定した利用側が、再コンパイルなしで別の動作になります。再コンパイルが前提でも、役割の指定が SENDER と RECEIVER のままなら、役割の検査で失敗させられます。
- 「新旧パケットの混在」は、パケットのヘッダーに通信種別の項目がないため (`porter_type.h:341-360`)、種別の違いを受信側で直接は検出できません。パケット形式を変える場合は、`POTR_PROTOCOL_VERSION` の照合で分離できます。
- 未確認: 移行が必要なテスト ケースの件数は数えていません。旧 3 種の名称でテストのソースを検索し、テスト ケースの単位で一覧にします。

## BL-010 リソースの共用と回帰検証

### 概要とリスク

参加者ごとにスレッドや大きな送受信領域を確保すると、サービスを集約しても資源消費が増えます。終了中の参加者削除と並行送信の競合も検証が必要です。

### 推奨される対応策

ハンドル、ソケット、スレッド、キュー、メモリの管理単位と解放順序を決めます。統計、トレース、`porter-test`、設定例、機能仕様、プロトコル、公開ヘッダー、API 文書、エクスポート試験を同期します。

### 受け入れ条件案

Linux/GCC と Windows/MSVC で単体試験と複数ホストの結合試験を行います。UDP ユニキャストの旧 1:1 構成と GROUP を同じ参加者数、経路数、通信量で比較し、ホストごとの使用ポート数、ソケット数、スレッド数、ハンドル数、メモリ使用量を記録します。TCP GROUP では N 台の各組が全経路で接続したとき、1 経路あたりの接続数が各局 `N - 1` 本、全体 `N × (N - 1) / 2` 本になることを確認し、待ち受けソケットを別に数えます。4 台の相互通信を含め、測定時点と削減効果の合否基準を決めます。並行送信、加入と離脱の反復、初期化失敗、終了時の解放を確認します。片方向 7 種の回帰結果も残します。

### 着手前の調査

フェーズ分けの案では、分岐の整理をフェーズ 1、測定と全体の回帰をフェーズ 7 で扱います。

- 現行の 1 ハンドルあたりのスレッドは、UDP の片方向の受信役が 2 本 (受信、通知)、UDP の送信役と旧双方向 2 種が 4 本 (受信、送信、ヘルス チェック、通知) です。TCP は、接続管理が経路ごとに 1 本、受信とヘルス チェックが接続中の経路ごとに各 1 本、送信と通知が各 1 本です。根拠は `prod/libsrc/porter/api/potr_service_open.c` の `start_threads_udp` (385 行) と `start_threads_tcp` (305 行)、各スレッドの生成箇所です。通信記録を有効にすると、記録用のスレッドが別に動きます (`prod/libsrc/porter/trace/trace_recorder.c:373`)。
- 4 台、1 経路の例では、旧 `unicast_bidir` の 3 ハンドルで各ホストに 12 スレッド、3 ソケット、3 ポートが要ります。UDP ユニキャスト GROUP が現行の N:1 のサーバーと同じ構成なら、4 スレッド、1 ソケット、1 ポートです。この数はソースから数えた値です。
- 「参加者ごとに大きな送受信領域を確保すると資源消費が増えます」は、現行の N:1 で裏付けが取れました。ピアを登録するたびに、送信ウィンドウ、受信ウィンドウ、断片の結合バッファーを確保します (`prod/libsrc/porter/potr_peer_table.c:299-326`)。ウィンドウ 1 つは `window_size × (potr_packet の大きさ + 1 + max_payload)` バイトです (`prod/libsrc/porter/protocol/window.c:69-71`)。既定値では、ピア 1 人あたり約 250 KB です。ピア表そのものは、サービスを開く時点で `max_peers` 個 (省略時 1024) の要素を確保します (`potr_peer_table.c:108`)。GROUP で参加者の数が設定から決まるなら、表の大きさを参加者の数に合わせられます。
- TCP GROUP は、現行の構成のままだとスレッドが増えます。BL-008 の調査に示します。
- 「終了中の参加者削除と並行送信の競合」に関わるロックの決まりです。`certificate_mutex` は `peers_mutex` の内側で取得します (`prod/include_internal/porter/potr_context.h:561`)。送信 API は、`peers_mutex` を保持したまま送信しません (`prod/libsrc/porter/api/potr_service_send.c:637-661`)。終了の処理は `prod/libsrc/porter/api/potr_service_close.c` (569 行) と `api/api_context_cleanup.c` です。
- 通信種別と役割を直接比べる分岐が広く散らばっています。出現数は BL-009 の調査に示します。種別を足す前に、性質を返す判定関数に置き換える作業 (フェーズ 1) を勧めます。判定関数は現在 4 つで (`potr_context.h:62-102`)、テストから直接使われているのは 1 ファイルだけです。種別ごとの期待値を表にした単体テストを先に足します。
- 同期が要る成果物です。公開ヘッダー (`prod/include/porter/`)、`docs/api.md`、`docs/config.md`、`docs/protocol.md`、`docs/functional-spec/`、`exportTest.cc`、`porter-test`、`porter-bench`、`prod/sample-config/porter-services.jsonc`、通信記録の書式 (`docs/functional-spec/trace.md`) です。`docs/doxybook2_public/` と `docs/doxybook2_internal/` は自動生成物で、手では直しません。
- cplat に関数を足す場合 (マルチキャストの自己ループの設定など) は、`mock_cplat` にも足します。モックのヘッダーを変えたら、提供元の app で `make` を実行してから porter をテストします。
- 未確認: スレッド数、ソケット数、メモリの実測値はありません。各種別でサービスを開き、OS の手段で数えます。ピア 1 人あたりのメモリは、`sizeof(potr_internal_peer_context)` と各確保量を単体テストで出力するか、ピア数を変えて使用量を測ります。
- 未確認: `porter-bench` と性能測定の手順が旧双方向の種別にどう依存するかは読んでいません。`prod/src/cmd/porter-bench/porter-bench.cc` と `docs/performance-measurement.md` を読みます。
