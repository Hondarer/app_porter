<!--
生成元: agree-before-implement スキル
文書種別: 簡易 ADR (lightadr)
最終更新日時: 2026-12-21 00:10:00 JST
最終更新エージェント: claude code のサブエージェント / セッション ID: session_01KJc53TUGH5Ji1XgS4Kgsn6
稼働 OS: Linux (WSL)
上流文書: `261220-porter-session-state-reset-overview.md`、`261220-porter-session-state-reset-discussion.md` (削除あり)
再開手順: 作業前に agree-before-implement スキル (`SKILL.md`) を読み込んでください (正規のスキル配置先に見つからない場合は、ワークスペースや環境内のパスから探索してください)。上流の `overview.md` がある場合はそこから進行位置を確認し、なければ単体の決定事項の記録として扱います。
-->

# 261220 porter の UDP セッション更新 簡易 ADR

この文書は、検討で得られた事実、ユーザーの選択とコメント、および現時点で有効な決定事項をまとめた簡易 ADR (Architectural Decision Record) です。  
「得られた事実」の行番号は、検討時の `app/porter` の HEAD `85e74793fa2a065e23e846ca6dcb1b5efb77f139` を基準とする 2026-12-20 の作業ツリーのものです。

## 決定事項一覧

| 決定 ID | 題名 | 最終更新日 | 源泉 |
| --- | --- | --- | --- |
| [LADR-001](#ladr-001-対策の時期と範囲) | 対策の時期と範囲 | 2026-12-20 | [Q-001](261220-porter-session-state-reset-discussion.md#q-001-bl-001-の対策時期)、[Q-002](261220-porter-session-state-reset-discussion.md#q-002-bl-002-の対策時期)、[Q-015](261220-porter-session-state-reset-discussion.md#q-015-流量制御による拒否の扱い) |
| [LADR-002](#ladr-002-旧セッションの破棄の記録) | 旧セッションの破棄の記録 | 2026-12-20 | [Q-003](261220-porter-session-state-reset-discussion.md#q-003-破棄理由を記録するパケット)、[Q-004](261220-porter-session-state-reset-discussion.md#q-004-旧セッションを示す記録値)、[Q-005](261220-porter-session-state-reset-discussion.md#q-005-受信記録の件数と時点)、[Q-006](261220-porter-session-state-reset-discussion.md#q-006-採用結果と記録処理の連携)、[Q-012](261220-porter-session-state-reset-discussion.md#q-012-破棄記録の受入条件) |
| [LADR-003](#ladr-003-断片の結合の状態の初期化) | 断片の結合の状態の初期化 | 2026-12-20 | [Q-007](261220-porter-session-state-reset-discussion.md#q-007-受信状態を初期化する範囲)、[Q-008](261220-porter-session-state-reset-discussion.md#q-008-未完の断片を破棄する条件)、[Q-009](261220-porter-session-state-reset-discussion.md#q-009-断片の初期化項目)、[Q-010](261220-porter-session-state-reset-discussion.md#q-010-初期化を適用する通信方式)、[Q-013](261220-porter-session-state-reset-discussion.md#q-013-断片の混入を防ぐ受入条件) |
| [LADR-004](#ladr-004-同じセッションの扱いの明文化) | 同じセッションの扱いの明文化 | 2026-12-20 | [Q-011](261220-porter-session-state-reset-discussion.md#q-011-同一セッションの扱いの明文化) |
| [LADR-005](#ladr-005-検証する環境) | 検証する環境 | 2026-12-20 | [Q-014](261220-porter-session-state-reset-discussion.md#q-014-検証する環境の範囲) |

## LADR-001 対策の時期と範囲

決定者: Tetsuo Honda  
最終更新日: 2026-12-20

### 背景と課題

2 件の残課題は porter サービス再編成の作業中に見つかり、再編成の最終仕様も同じ箇所を変える予定がありました。再編成の中で直すか、先に独立して直すかを決める必要がありました。

### 得られた事実

- [再実行の記録 187-188 行](261218-porter-service-reorganization-backlog.md#L187-L188) では、マルチキャストで受信役 C が送信者 B の B1 を採用した後、送信者 A の A2 を採用せず、受信記録は OK でした。 ([Q-001](261220-porter-session-state-reset-discussion.md#q-001-bl-001-の対策時期) の Context)
- [残課題一覧 42-54 行](261219-porter-service-reorganization-backlog.md#L42-L54) はフェーズ 1 での修正を予定しています。 ([Q-002](261220-porter-session-state-reset-discussion.md#q-002-bl-002-の対策時期) の Context)
- [thread_recv_dispatch.c 116-128 行](../../../prod/libsrc/porter/thread/thread_recv_dispatch.c#L116-L128) は通知キューの容量超過で拒否している相手なら採用判定の前に戻ります。 ([Q-015](261220-porter-session-state-reset-discussion.md#q-015-流量制御による拒否の扱い) の Context)

### 決定

- BL-001 の対策時期: 再編成の受信処理の変更に先立ち、独立に対策します。
- BL-002 の対策時期: ピアごとの受信処理の再編成に先立ち、独立に対策します。
- 流量制御による拒否の扱い: 採用判定前の拒否は別の課題として扱います。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-20 08:55 | [Q-001](261220-porter-session-state-reset-discussion.md#q-001-bl-001-の対策時期) | A | なし | 新規に決定 |
| 2026-12-20 08:55 | [Q-002](261220-porter-session-state-reset-discussion.md#q-002-bl-002-の対策時期) | A | なし | 新規に決定 |
| 2026-12-20 08:55 | [Q-015](261220-porter-session-state-reset-discussion.md#q-015-流量制御による拒否の扱い) | A | なし | 新規に決定 |

## LADR-002 旧セッションの破棄の記録

決定者: Tetsuo Honda  
最終更新日: 2026-12-20

### 背景と課題

旧セッションとして退けた UDP の DATA が、通信記録で OK として残り、破棄の原因を追えませんでした。

### 得られた事実

- [thread_recv_dispatch.c 111-140 行](../../../prod/libsrc/porter/thread/thread_recv_dispatch.c#L111-L140) では DATA と PING が同じ判定を通ります。 ([Q-003](261220-porter-session-state-reset-discussion.md#q-003-破棄理由を記録するパケット) の Context)
- [trace_point.h 60-67 行](../../../prod/include_internal/porter/trace/trace_point.h#L60-L67) は未登録と旧セッションに同じ `POTR_TRACE_DISCARD_SESSION` を割り当てています。 ([Q-004](261220-porter-session-state-reset-discussion.md#q-004-旧セッションを示す記録値) の Context)
- [potr_recv_thread.c 785-806 行](../../../prod/libsrc/porter/thread/potr_recv_thread.c#L785-L806) は返送前に `POTR_TRACE_RESULT_OK` を記録します。 ([Q-005](261220-porter-session-state-reset-discussion.md#q-005-受信記録の件数と時点) の Context)
- [thread_recv_session.h 27-38 行](../../../prod/libsrc/porter/thread/thread_recv_session.h#L27-L38) で採用関数 `thread_recv_session_adopt` の 0 は旧セッションを表します。 ([Q-006](261220-porter-session-state-reset-discussion.md#q-006-採用結果と記録処理の連携) の Context)
- [threadRecvDispatchTest.cc 77-88 行](../../../test/src/libporter/threadRecvDispatchTest/threadRecvDispatchTest.cc#L77-L88) は旧 DATA の相乗り情報を受理しないことを調べます。 ([Q-012](261220-porter-session-state-reset-discussion.md#q-012-破棄記録の受入条件) の Context)

### 決定

- 破棄理由を記録するパケット: 実際に旧セッションとして退けた全種別を対象にします。
- 旧セッションを示す記録値: 既存値を使い、前後の記録と合わせて区別します。
- 受信記録の件数と時点: 該当する OK を破棄理由に置き換え、受信 1 件につき 1 件にします。
- 採用結果と記録処理の連携: 採用したかどうかが確定する箇所で記録します。
- 破棄記録の受入条件: 保存した通信記録と利用側の通知まで照合します。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-20 08:55 | [Q-003](261220-porter-session-state-reset-discussion.md#q-003-破棄理由を記録するパケット) | A | なし | 新規に決定 |
| 2026-12-20 08:55 | [Q-004](261220-porter-session-state-reset-discussion.md#q-004-旧セッションを示す記録値) | A | なし | 新規に決定 |
| 2026-12-20 08:55 | [Q-005](261220-porter-session-state-reset-discussion.md#q-005-受信記録の件数と時点) | A | なし | 新規に決定 |
| 2026-12-20 08:55 | [Q-006](261220-porter-session-state-reset-discussion.md#q-006-採用結果と記録処理の連携) | A | なし | 新規に決定 |
| 2026-12-20 08:55 | [Q-012](261220-porter-session-state-reset-discussion.md#q-012-破棄記録の受入条件) | A | なし | 新規に決定 |

## LADR-003 断片の結合の状態の初期化

決定者: Tetsuo Honda  
最終更新日: 2026-12-20

### 背景と課題

セッションの更新で、UDP の断片の結合の状態 (長さ、個数、圧縮の印) が残り、旧セッションの断片が新しいデータにつながるおそれがありました。

### 得られた事実

- [session.md 27-28 行](../../functional-spec/session.md#L27-L28) は旧通信の受信状態の破棄を求めています。 ([Q-007](261220-porter-session-state-reset-discussion.md#q-007-受信状態を初期化する範囲) の Context)
- [thread_recv_fin.c 127 行](../../../prod/libsrc/porter/thread/thread_recv_fin.c#L127) と [thread_recv_health.c 425-431 行](../../../prod/libsrc/porter/thread/thread_recv_health.c#L425-L431) はサービスの既知フラグを落とします。 ([Q-008](261220-porter-session-state-reset-discussion.md#q-008-未完の断片を破棄する条件) の Context)
- [残課題一覧 42 行](261219-porter-service-reorganization-backlog.md#L42) は長さと個数を挙げています。 ([Q-009](261220-porter-session-state-reset-discussion.md#q-009-断片の初期化項目) の Context)
- [potr_recv_thread.c 975 行](../../../prod/libsrc/porter/thread/potr_recv_thread.c#L975) と同 1052 行では TCP も採用関数を呼びます。 ([Q-010](261220-porter-session-state-reset-discussion.md#q-010-初期化を適用する通信方式) の Context)
- [threadRecvWindowRejectTest.cc 660-705 行](../../../test/src/libporter/threadRecvWindowTest/threadRecvWindowRejectTest.cc#L660-L705) は採用後の流量制御を調べます。 ([Q-013](261220-porter-session-state-reset-discussion.md#q-013-断片の混入を防ぐ受入条件) の Context)

### 決定

- 受信状態を初期化する範囲: 既存処理を点検し、変更は断片の初期化に限ります。
- 未完の断片を破棄する条件: 未知からの採用と既知からの更新の両方で破棄します。
- 断片の初期化項目: 長さ、個数、圧縮フラグの 3 項目を消します。
- 初期化を適用する通信方式: 現行 UDP の各種別に適用し、TCP の動作を維持します。
- 断片の混入を防ぐ受入条件: 内部状態に加え、配送内容と回数を確認します。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-20 08:55 | [Q-007](261220-porter-session-state-reset-discussion.md#q-007-受信状態を初期化する範囲) | A | なし | 新規に決定 |
| 2026-12-20 08:55 | [Q-008](261220-porter-session-state-reset-discussion.md#q-008-未完の断片を破棄する条件) | A | なし | 新規に決定 |
| 2026-12-20 08:55 | [Q-009](261220-porter-session-state-reset-discussion.md#q-009-断片の初期化項目) | A | なし | 新規に決定 |
| 2026-12-20 08:55 | [Q-010](261220-porter-session-state-reset-discussion.md#q-010-初期化を適用する通信方式) | A | なし | 新規に決定 |
| 2026-12-20 08:55 | [Q-013](261220-porter-session-state-reset-discussion.md#q-013-断片の混入を防ぐ受入条件) | A | なし | 新規に決定 |

## LADR-004 同じセッションの扱いの明文化

決定者: Tetsuo Honda  
最終更新日: 2026-12-20

### 背景と課題

同じセッションの扱いが、宣言のコメントと文書に書かれていませんでした。

### 得られた事実

- [protocol.md 255-266 行](../../protocol.md#L255-L266) の手順は、開始時刻も ID も等しい入力を「それ以外」として破棄するようにも読めます。 ([Q-011](261220-porter-session-state-reset-discussion.md#q-011-同一セッションの扱いの明文化) の Context)

### 決定

- 同一セッションの扱いの明文化: 宣言のコメントと protocol.md の両方に明記します。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-20 08:55 | [Q-011](261220-porter-session-state-reset-discussion.md#q-011-同一セッションの扱いの明文化) | A | なし | 新規に決定 |

## LADR-005 検証する環境

決定者: Tetsuo Honda  
最終更新日: 2026-12-20

### 背景と課題

検証する環境の範囲を決める必要がありました。

### 得られた事実

- [再編成の最終仕様 346 行](261219-porter-service-reorganization-design.md#L346) は再編成に WSL、Windows、CI と 2 台間の確認を求めます。 ([Q-014](261220-porter-session-state-reset-discussion.md#q-014-検証する環境の範囲) の Context)

### 決定

- 検証する環境の範囲: 両環境の局所試験を独立案件の受入条件にします。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-20 08:55 | [Q-014](261220-porter-session-state-reset-discussion.md#q-014-検証する環境の範囲) | A | なし | 新規に決定 |
