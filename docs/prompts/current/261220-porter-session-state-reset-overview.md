<!--
生成元: agree-before-implement スキル
文書種別: 全体管理文書 (overview)
最終更新日時: 2026-12-26 15:31:30 JST
最終更新エージェント: claude code / セッション ID: session_01KJc53T1R1GDcwNHSVt5a4a
稼働 OS: Linux (WSL)
上流文書: `261219-porter-service-reorganization-backlog.md` (削除あり)
下流文書: `261220-porter-session-state-reset-discussion.md`、`261220-porter-session-state-reset-lightadr.md`、`261220-porter-session-state-reset-design.md`、`261220-porter-session-state-reset-backlog.md` (削除されている場合あり)
再開手順: 作業前に agree-before-implement スキル (`SKILL.md`) を読み込んでください (正規のスキル配置先に見つからない場合は、ワークスペースや環境内のパスから探索してください)。この文書と最新の検討用 Markdown、対象成果物の実態を照合し、作業 WBS の `← **CURRENT**` (並行待機時は `🔁️`) から再開します。
-->

# 261220 porter の UDP セッション更新 全体管理

## 案件の識別

検討 ID: 261220-porter-session-state-reset

作成日: 2026-12-20

検討用 Markdown の版: 2

状態: 完了

## 作業 WBS と進捗管理

凡例: ⏸️ 未着手、🔁️ 実施中、🚫 ブロック中、⚠️ 要注意、✅ 完了。現在取り組んでいる末端項目の末尾に `← **CURRENT**` を付けます。

- ✅ 1. 検討用 Markdown のための情報収集と質問の実施
    - ✅ 1.1. BL-001 と BL-002 の本文、HEAD、作業ツリー、再編成の最終仕様の照合
    - ✅ 1.2. 版 1 の論点の抽出と確認項目 ([Q-001](261220-porter-session-state-reset-discussion.md#q-001-bl-001-の対策時期) から [Q-015](261220-porter-session-state-reset-discussion.md#q-015-流量制御による拒否の扱い)) の作成
    - ✅ 1.3. 版 1 のユーザー回答の受付と記録
    - ✅ 1.4. 回答の検証、簡易 ADR (`261220-porter-session-state-reset-lightadr.md`) への反映、作業 WBS の見直し
- ✅ 2. 前提合意と残懸念の解消 (第 1 ゲート: 自動通過)
    - ✅ 2.1. 全 6 観点の根拠と未解決事項・質問がないことの確認
    - ✅ 2.2. 回答と簡易 ADR の照合、更新対象、受入条件、検討用 Markdown の合意版の記録
- ✅ 3. 最終仕様の作成と承認の受付 (第 2 ゲート)
    - ✅ 3.1. 最終仕様 (`261220-porter-session-state-reset-design.md`) の作成
    - ✅ 3.2. 再編成との分担、受入条件、正本への反映計画の照合
    - ✅ 3.3. 最終仕様に従った作業への承認の受付 (第 2 ゲート)
- ✅ 4. 承認された最終仕様に従った作業の実施
    - ✅ 4.1. 並行作業後の `potr_recv_thread.c`、`thread_recv_dispatch.c`、`thread_recv_session.c` の差分と担当範囲の再確認
    - ✅ 4.2. BL-001 の受信記録の修正 (`potr_recv_thread.c`、`thread_recv_dispatch.c`、`thread_recv_dispatch.h`、REJECT を含める場合は `thread_recv_window.c` と `thread_recv_window.h`)
    - ✅ 4.3. 記録値や記録方法を変更する場合の定義と本文の扱いの照合 (`prod/include_internal/porter/trace/trace_point.h`、`prod/libsrc/porter/trace/trace_point.c`)
    - ✅ 4.4. BL-002 の採用時の断片初期化と契約の更新 (`thread_recv_session.c`、`thread_recv_session.h`)、結合処理との照合 (`thread_recv_slot.c`、`thread_recv_slot.h`)
    - ✅ 4.5. 振り分け関数の引数を変える場合のモックの同期 (`test/include/mock_porter.h`、`test/libsrc/mock_porter/mock_porter.cc`、`test/libsrc/mock_porter/thread/mock_thread_recv_dispatch_packet.cc`)
    - ✅ 4.6. BL-001 の記録件数、破棄理由、本文と通知の確認の追加 (`potrRecvThreadTest/potrRecvThreadTest.cc`、`threadRecvDispatchTest/threadRecvDispatchTest.cc`、`tracePointTest/tracePointTest.cc`)
    - ✅ 4.7. BL-002 の採用条件の単体テストの追加候補 (`threadRecvSessionTest/makefile`、`threadRecvSessionTest/makepart.mk`、`threadRecvSessionTest/threadRecvSessionTest.cc`)、配送と窓の回帰確認 (`threadRecvSlotTest/threadRecvSlotTest.cc`、`threadRecvWindowTest/threadRecvWindowRejectTest.cc`)
    - ✅ 4.8. `docs/functional-spec/trace.md`、`session.md`、`message.md` の要件の見直し、合意した条件の `docs/protocol.md` と `thread_recv_session.h` への反映
    - ✅ 4.9. 実行が許可された段階での上記ディレクトリの局所ビルド、試験、内容のある `.warn` の確認、変更文書の機械整形 (Linux: 7 ディレクトリ 245 件が成功し、内容のある .warn なし。codex の作業を Claude Code が引き継いで点検の指摘 6 項目を直した。porter 72e4e11 でコミット。Windows は 7 ディレクトリとも Linux と同じ件数で全件成功し、警告 0、C4244 なし。確認方法: CI の結果と警告のまとめを見る) CI (ルート 9b421f77、実行 50610490851) は全ジョブ成功。注釈は Pages の成果物の大きさの警告 (既知) だけで、warnings-summary も成功。
    - ✅ 4.10. 記録と配送の結果の受入条件との照合、簡易 ADR (`261220-porter-session-state-reset-lightadr.md`) の最終確認 (受入条件 1 から 3 は適合。簡易 ADR は決定の内容を変えずに説明文と行番号の基準を補った。未確認: 受入条件 4 と 5 は単体テストの組み合わせによる部分適合で、記録の保存と、認証と再送攻撃の検査を通した通しの試験がない。確認方法: 4.12 の試験) (4.12 の試験の Linux と Windows での成功により、受入条件 4 と 5 も適合)
    - ✅ 4.11. 残課題の整理と必要時の `261220-porter-session-state-reset-backlog.md` の再構築、対策元の 2 件の状態との照合 (backlog を整理済みで作成。BL-001: 流量制御で拒否した DATA と PING の記録、BL-002: 追跡中でないセッションの FLOW_CONTROL の記録。対策元の BL-001 と BL-002 を対応済みにした)
    - ✅ 4.12. 受入条件 4 と 5 の通しの試験の追加 (記録を有効にし、認証と再送攻撃の検査を通して B1 → 旧 A2 を入力し、保存した記録を開始時刻と ID で照合して通知と突き合わせる。porter の作業ツリーにある再編成のフェーズ 2 の未コミットの変更がコミットされてから行う。受信の形式が変わるため、いま作ると HEAD と異なる状態で確かめることになる) (porter ea606d7。Linux と Windows で成功。CI 51551058416)
- ✅ 5. 成果物の承認の受付 (第 3 ゲート)
    - ✅ 5.1. 成果物、検証結果、解消した課題と残課題の提示
    - ✅ 5.2. 成果物の承認の受付と終了処理 (第 3 ゲート)

## 対象と参照資料

対象成果物: porter の UDP 受信処理、通信記録、断片の結合、関連する単体テストと仕様文書

今回の対象範囲: BL-001 の旧セッションによる DATA の破棄理由と、BL-002 の新しい通信に旧断片が混入する問題について、対策範囲と受入条件を検討します。  
作業 WBS の 4 は候補です。  
ファイル名だけの C ソースとヘッダーは `app/porter/prod/libsrc/porter/thread/`、テストの相対パスは `app/porter/test/src/libporter/` を起点とします。  
ほかの `prod/`、`test/`、`docs/` は `app/porter/` を起点とします。

書き込み可能な検討文書: この全体管理文書と `261220-porter-session-state-reset-discussion.md` のみ

今回の依頼では、Git の書き込み、ビルド、試験を行いません。  
対策元の残課題一覧には、開始時の状態、方針合意、実装と検証の結果、整理時の最終状態を書き込みません。  
後続の作業も今回の依頼では承認されていません。

参照資料と版:

- 2026-12-20 の依頼と [対策元の残課題一覧](261219-porter-service-reorganization-backlog.md) (2026-12-19 21:01:40 JST、BL-001 と BL-002 は未着手)
- [再編成の最終仕様](261219-porter-service-reorganization-design.md) (2026-12-20 07:52:00 JST、フェーズ 1、送信者の照合、ピアの寿命、AC-01、AC-12) と [マルチキャストの再実行記録](261218-porter-service-reorganization-backlog.md) (2026-12-19 16:48:01 JST、BL-002)
- `app/porter` の HEAD `85e74793fa2a065e23e846ca6dcb1b5efb77f139` と 2026-12-20 の作業ツリー。機能仕様の [通信記録](../../functional-spec/trace.md)、[セッション識別](../../functional-spec/session.md)、[メッセージ構成](../../functional-spec/message.md)、[プロトコル](../../protocol.md)、[porter の規範](../../coding-guideline.md)、作業 WBS の実装と既存の試験ソース
- ワークスペースの HEAD `b897edd0683ef0cb65ac231b97132e51626465b8` を基準とする作業ツリーの [共通コーディング規範](../../../../general/docs/coding-guideline.md)、[テスト方法](../../../../../framework/testfw/docs/how-to-test.md)、[文章規範](../../../../../framework/docsfw/docs/japanese-technical-writing-guideline.md)、`.claude/skills/agree-before-implement/` の手順とテンプレート

### 着手時の照合結果

行番号は明示しない限り作業ツリーのものです。  
別の作業者が通信種別と役割の比較を判定関数に置き換えています。  
`potr_recv_thread.c` の HEAD 594-595 行が作業ツリーの 594 行にまとまり、UDP の OK の記録は 787 行から 786 行に、TCP の破棄記録は 940 行から 939 行に移りました。  
N 対 1 の 374-375 行と、別の TCP の記録点 (`potr_connect_thread.c` の 975 行) は同じです。

`thread_recv_dispatch.c` の 55、306 行と `thread_recv_session.c` の 266、294、338、367、398 行にも判定関数への置き換えがあります。  
両版とも振り分けの 137-139 行で旧入力の理由を記録せず、セッション採用の 46-78、137-154 行で断片の長さ、個数、圧縮フラグを消していません。  
`thread_recv_slot.c` の 123-171 行の結合処理に差はありません。  
いずれもソースの照合結果であり、実行時の再現は確認していません。

## 観点別の確認

Table: 対策の前提と未解決の判断

| 観点 | 状態 | 根拠・関連 Q |
| --- | --- | --- |
| 目的・利用者 | 確認済み | 障害調査者が破棄理由を追え、利用側が別の通信の断片を含むメッセージを受け取らないこと。POTR-TRACE-FUNC-028、POTR-SESSION-FUNC-002、POTR-MESSAGE-FUNC-006。版 2 の回答により確定 (lightadr.md) |
| 範囲・境界 | 確認済み | 再編成との分担、対象の種別、流量制御による拒否 [Q-001](261220-porter-session-state-reset-discussion.md#q-001-bl-001-の対策時期)、[Q-002](261220-porter-session-state-reset-discussion.md#q-002-bl-002-の対策時期)、[Q-003](261220-porter-session-state-reset-discussion.md#q-003-破棄理由を記録するパケット)、[Q-010](261220-porter-session-state-reset-discussion.md#q-010-初期化を適用する通信方式)、[Q-015](261220-porter-session-state-reset-discussion.md#q-015-流量制御による拒否の扱い)。版 2 の回答により確定 (lightadr.md) |
| 入力・根拠 | 確認済み | 対策元の 2 件、再編成の最終仕様、HEAD と作業ツリーを照合。担当箇所の差分は着手時の照合結果に記載。版 2 の回答により確定 (lightadr.md) |
| 整合性・依存関係 | 確認済み | 記録値、記録順、採用結果の伝達、正本との整合 [Q-004](261220-porter-session-state-reset-discussion.md#q-004-旧セッションを示す記録値)、[Q-005](261220-porter-session-state-reset-discussion.md#q-005-受信記録の件数と時点)、[Q-006](261220-porter-session-state-reset-discussion.md#q-006-採用結果と記録処理の連携)、[Q-011](261220-porter-session-state-reset-discussion.md#q-011-同一セッションの扱いの明文化)。版 2 の回答により確定 (lightadr.md) |
| 実現性・例外 | 確認済み | 初期化の範囲、未知からの採用、圧縮状態 [Q-007](261220-porter-session-state-reset-discussion.md#q-007-受信状態を初期化する範囲)、[Q-008](261220-porter-session-state-reset-discussion.md#q-008-未完の断片を破棄する条件)、[Q-009](261220-porter-session-state-reset-discussion.md#q-009-断片の初期化項目)。版 2 の回答により確定 (lightadr.md) |
| 受入条件・検証 | 確認済み | 保存結果、配送内容、実行環境 [Q-012](261220-porter-session-state-reset-discussion.md#q-012-破棄記録の受入条件)、[Q-013](261220-porter-session-state-reset-discussion.md#q-013-断片の混入を防ぐ受入条件)、[Q-014](261220-porter-session-state-reset-discussion.md#q-014-検証する環境の範囲)。版 2 の回答により確定 (lightadr.md) |

## 質問一覧

Table: 版 1 の質問と関連する判断

| Q-ID | 論点 | 状態 | 依存・関連 | 反映先の決定 |
| --- | --- | --- | --- | --- |
| [Q-001](261220-porter-session-state-reset-discussion.md#q-001-bl-001-の対策時期) | BL-001 の対策時期 | 解決済み | [Q-002](261220-porter-session-state-reset-discussion.md#q-002-bl-002-の対策時期)、[Q-003](261220-porter-session-state-reset-discussion.md#q-003-破棄理由を記録するパケット)、[Q-012](261220-porter-session-state-reset-discussion.md#q-012-破棄記録の受入条件) | LADR-001 |
| [Q-002](261220-porter-session-state-reset-discussion.md#q-002-bl-002-の対策時期) | BL-002 の対策時期 | 解決済み | [Q-001](261220-porter-session-state-reset-discussion.md#q-001-bl-001-の対策時期)、[Q-007](261220-porter-session-state-reset-discussion.md#q-007-受信状態を初期化する範囲)、[Q-013](261220-porter-session-state-reset-discussion.md#q-013-断片の混入を防ぐ受入条件) | LADR-001 |
| [Q-003](261220-porter-session-state-reset-discussion.md#q-003-破棄理由を記録するパケット) | 破棄理由を記録するパケット | 解決済み | [Q-001](261220-porter-session-state-reset-discussion.md#q-001-bl-001-の対策時期)、[Q-004](261220-porter-session-state-reset-discussion.md#q-004-旧セッションを示す記録値)、[Q-005](261220-porter-session-state-reset-discussion.md#q-005-受信記録の件数と時点)、[Q-006](261220-porter-session-state-reset-discussion.md#q-006-採用結果と記録処理の連携)、[Q-015](261220-porter-session-state-reset-discussion.md#q-015-流量制御による拒否の扱い) | LADR-002 |
| [Q-004](261220-porter-session-state-reset-discussion.md#q-004-旧セッションを示す記録値) | 旧セッションを示す記録値 | 解決済み | [Q-003](261220-porter-session-state-reset-discussion.md#q-003-破棄理由を記録するパケット)、[Q-005](261220-porter-session-state-reset-discussion.md#q-005-受信記録の件数と時点)、[Q-012](261220-porter-session-state-reset-discussion.md#q-012-破棄記録の受入条件) | LADR-002 |
| [Q-005](261220-porter-session-state-reset-discussion.md#q-005-受信記録の件数と時点) | 受信記録の件数と時点 | 解決済み | [Q-003](261220-porter-session-state-reset-discussion.md#q-003-破棄理由を記録するパケット)、[Q-004](261220-porter-session-state-reset-discussion.md#q-004-旧セッションを示す記録値)、[Q-006](261220-porter-session-state-reset-discussion.md#q-006-採用結果と記録処理の連携)、[Q-012](261220-porter-session-state-reset-discussion.md#q-012-破棄記録の受入条件) | LADR-002 |
| [Q-006](261220-porter-session-state-reset-discussion.md#q-006-採用結果と記録処理の連携) | 採用結果と記録処理の連携 | 解決済み | [Q-003](261220-porter-session-state-reset-discussion.md#q-003-破棄理由を記録するパケット)、[Q-005](261220-porter-session-state-reset-discussion.md#q-005-受信記録の件数と時点)、[Q-012](261220-porter-session-state-reset-discussion.md#q-012-破棄記録の受入条件)、[Q-015](261220-porter-session-state-reset-discussion.md#q-015-流量制御による拒否の扱い) | LADR-002 |
| [Q-007](261220-porter-session-state-reset-discussion.md#q-007-受信状態を初期化する範囲) | 受信状態を初期化する範囲 | 解決済み | [Q-002](261220-porter-session-state-reset-discussion.md#q-002-bl-002-の対策時期)、[Q-008](261220-porter-session-state-reset-discussion.md#q-008-未完の断片を破棄する条件)、[Q-009](261220-porter-session-state-reset-discussion.md#q-009-断片の初期化項目)、[Q-010](261220-porter-session-state-reset-discussion.md#q-010-初期化を適用する通信方式) | LADR-003 |
| [Q-008](261220-porter-session-state-reset-discussion.md#q-008-未完の断片を破棄する条件) | 未完の断片を破棄する条件 | 解決済み | [Q-007](261220-porter-session-state-reset-discussion.md#q-007-受信状態を初期化する範囲)、[Q-009](261220-porter-session-state-reset-discussion.md#q-009-断片の初期化項目)、[Q-011](261220-porter-session-state-reset-discussion.md#q-011-同一セッションの扱いの明文化)、[Q-013](261220-porter-session-state-reset-discussion.md#q-013-断片の混入を防ぐ受入条件) | LADR-003 |
| [Q-009](261220-porter-session-state-reset-discussion.md#q-009-断片の初期化項目) | 断片の初期化項目 | 解決済み | [Q-007](261220-porter-session-state-reset-discussion.md#q-007-受信状態を初期化する範囲)、[Q-008](261220-porter-session-state-reset-discussion.md#q-008-未完の断片を破棄する条件)、[Q-010](261220-porter-session-state-reset-discussion.md#q-010-初期化を適用する通信方式)、[Q-013](261220-porter-session-state-reset-discussion.md#q-013-断片の混入を防ぐ受入条件) | LADR-003 |
| [Q-010](261220-porter-session-state-reset-discussion.md#q-010-初期化を適用する通信方式) | 初期化を適用する通信方式 | 解決済み | [Q-007](261220-porter-session-state-reset-discussion.md#q-007-受信状態を初期化する範囲)、[Q-009](261220-porter-session-state-reset-discussion.md#q-009-断片の初期化項目)、[Q-013](261220-porter-session-state-reset-discussion.md#q-013-断片の混入を防ぐ受入条件) | LADR-003 |
| [Q-011](261220-porter-session-state-reset-discussion.md#q-011-同一セッションの扱いの明文化) | 同一セッションの扱いの明文化 | 解決済み | [Q-008](261220-porter-session-state-reset-discussion.md#q-008-未完の断片を破棄する条件)、[Q-013](261220-porter-session-state-reset-discussion.md#q-013-断片の混入を防ぐ受入条件) | LADR-004 |
| [Q-012](261220-porter-session-state-reset-discussion.md#q-012-破棄記録の受入条件) | 破棄記録の受入条件 | 解決済み | [Q-001](261220-porter-session-state-reset-discussion.md#q-001-bl-001-の対策時期)、[Q-004](261220-porter-session-state-reset-discussion.md#q-004-旧セッションを示す記録値)、[Q-005](261220-porter-session-state-reset-discussion.md#q-005-受信記録の件数と時点)、[Q-006](261220-porter-session-state-reset-discussion.md#q-006-採用結果と記録処理の連携)、[Q-013](261220-porter-session-state-reset-discussion.md#q-013-断片の混入を防ぐ受入条件)、[Q-014](261220-porter-session-state-reset-discussion.md#q-014-検証する環境の範囲)、[Q-015](261220-porter-session-state-reset-discussion.md#q-015-流量制御による拒否の扱い) | LADR-002 |
| [Q-013](261220-porter-session-state-reset-discussion.md#q-013-断片の混入を防ぐ受入条件) | 断片の混入を防ぐ受入条件 | 解決済み | [Q-002](261220-porter-session-state-reset-discussion.md#q-002-bl-002-の対策時期)、[Q-008](261220-porter-session-state-reset-discussion.md#q-008-未完の断片を破棄する条件)、[Q-009](261220-porter-session-state-reset-discussion.md#q-009-断片の初期化項目)、[Q-010](261220-porter-session-state-reset-discussion.md#q-010-初期化を適用する通信方式)、[Q-011](261220-porter-session-state-reset-discussion.md#q-011-同一セッションの扱いの明文化)、[Q-012](261220-porter-session-state-reset-discussion.md#q-012-破棄記録の受入条件)、[Q-014](261220-porter-session-state-reset-discussion.md#q-014-検証する環境の範囲) | LADR-003 |
| [Q-014](261220-porter-session-state-reset-discussion.md#q-014-検証する環境の範囲) | 検証する環境の範囲 | 解決済み | [Q-012](261220-porter-session-state-reset-discussion.md#q-012-破棄記録の受入条件)、[Q-013](261220-porter-session-state-reset-discussion.md#q-013-断片の混入を防ぐ受入条件) | LADR-005 |
| [Q-015](261220-porter-session-state-reset-discussion.md#q-015-流量制御による拒否の扱い) | 流量制御による拒否の扱い | 解決済み | [Q-003](261220-porter-session-state-reset-discussion.md#q-003-破棄理由を記録するパケット)、[Q-006](261220-porter-session-state-reset-discussion.md#q-006-採用結果と記録処理の連携)、[Q-012](261220-porter-session-state-reset-discussion.md#q-012-破棄記録の受入条件) | LADR-001 |

## 対象成果物と合意版

最終仕様の設計書: `261220-porter-session-state-reset-design.md`

検討用 Markdown の合意版 (第 1 ゲート): 版 2 (2026-12-20 09:45。全 Q が解決済みで、6 観点に根拠があり、lightadr.md の決定が各 Q の最終回答と一致することを確認)

最終仕様の合意版 (第 2 ゲート): 2026-12-20 09:45:33 JST 版 (Tetsuo Honda が 2026-12-20 09:51 に承認)

更新予定の成果物: 最終仕様の「作業の順序と受入条件」のとおり (app/porter の受信の採用処理、振り分け、受信記録、モック、テスト、docs/protocol.md)

受入条件: 最終仕様の「作業の順序と受入条件」の 1 から 5

## 経緯

Table: 案件開始と質問の作成時刻

| 日時 (JST) | 出来事 | 内容・参照先 |
| --- | --- | --- |
| 2026-12-20 07:59 | 案件の開始 | 全体管理文書と検討用 Markdown を作成 |
| 2026-12-20 08:03 | 検討用 Markdown の版 1 の作成 | BL-001 と BL-002 の確認項目 15 件を提示 |
| 2026-12-20 08:55 | 版 1 の回答の記録 | 全 15 件が推奨の A で、補足はありません。決定は lightadr.md の LADR-001 から LADR-005 に記録しました |
| 2026-12-20 09:45 | 第 1 ゲートの自動通過 | 全 Q の解決と 6 観点の根拠を確認し、版 2 を合意版としました。最終仕様の作成に進みます |
| 2026-12-20 09:45 | 最終仕様の作成 | codex が作成し、まとめ役が決定との一致を確かめ、決定と既存の規則から一意に決まる細部を補いました。第 2 ゲートの承認を依頼します |
| 2026-12-20 09:51 | 第 2 ゲートの承認 | Tetsuo Honda が最終仕様を承認しました |
| 2026-12-20 19:06 | 実装の記録 | 実装 (codex) と点検の指摘の手直し (Claude Code が引き継ぎ) を終え、porter 72e4e11 (ルート 87b7b643) でコミットした。4.1 から 4.8 を完了とし、4.9 の Windows の確認と CI を待つ |
| 2026-12-20 19:18 | Windows の確認の完了 | Windows の 7 ディレクトリで全件成功 (threadRecvSessionTest 2、threadRecvSlotTest 5、tracePointTest 10、threadRecvDispatchTest 8、threadRecvWindowTest 28、potrRecvThreadTest 24、potrFlowControlTest 168)。警告 0、make clean 後の git status は空。残りは CI |
| 2026-12-21 00:00 | CI の確認 | ルート 9b421f77 の CI が全ジョブ成功。️ 4.9. を完了にした |
| 2026-12-24 13:43 | 4.12 の着手 | 再編成のフェーズ 1 から 3 がコミットされたため、受入条件 4 と 5 の通しの試験を Opus 5.6 medium に委譲した。再編成の後の仕様でも同じ結果になるかを、先に確かめてから試験を加える |
| 2026-12-24 13:48 | 4.12 の条件の確認 | 実際に動かすと、暗号化を有効にした場合、旧い `A2` は採用判定より前の再送攻撃の検査で破棄され、理由は `POTR_TRACE_DISCARD_REPLAY` になった。暗号化なしでは、受入条件のとおり `POTR_TRACE_DISCARD_SESSION` になる。どちらも `A2` の通知は 0 件だった。最終仕様の「リプレイ検査による破棄には `POTR_TRACE_DISCARD_REPLAY` を維持する」と、Q-012 の「採用前の検査での破棄は区別する」から、暗号化の有無で期待値を分けることに決まるため、受入条件 5 に補足を加え、4 通りの試験を作ることにした。製品の動作は変えない |
| 2026-12-24 13:59 | 4.12 の試験の追加 | 暗号化の有無と、開始時刻が前の場合、同時刻で ID が小さい場合の組み合わせの 4 件を、`certificateTest` に加えた (ea606d7)。実際のソケットで送り、保存した記録ファイルを読み出して、通知と突き合わせる。Linux の 2 ディレクトリの 201 件が成功し、加えた 4 件は 20 回の繰り返しでも失敗がなかった。採用判定での破棄、理由の記録、本文を残さない処理、再送攻撃の検査での新旧の比較を外すと、対応する試験が失敗することを担当が確かめた。Windows は CI で確かめる |
| 2026-12-24 18:01 | 4.12 の試験のコメントの位置の修正 | `check_functional_spec.py` が、4.12 で加えた試験の要件コメントの位置の誤りを 1 件報告したため、位置を直した (8e40f40)。このとき `make test` を動かさずに push し、エビデンスの生成が失敗して `certificateTest` の全件が失敗する状態にした。ほかの担当の指摘で分かり、サブ手順の参照を試験の本体の先頭へ移した (16e8e9c)。`certificateTest` の 79 件が `make test` で成功し、`check_functional_spec.py` と `check_test_comments.py` の指摘もない。誤りを含む CI 51549811690 は止め、新しい版で起動し直した |
| 2026-12-24 23:04 | Windows での通しの試験の成功と受入条件の判定 | CI 51551058416 (ルート e316d5bc) の全ジョブが成功した。警告の成果物は 0 件、注釈は既知の 1 件だけ。4.12 の 4 通りの試験を含む `certificateTest` の 79 件が、Windows と Oracle Linux 8、9、10 で成功した。受入条件をすべて満たした。成果物の承認は、ユーザーの方針により、全案件の完了時にまとめて求める |
| 2026-12-26 15:31 | 成果物の承認 (第 3 ゲート) | ユーザーが対話で「成果を承認します。」と回答し、24 件をまとめて承認した。案件を完了とした |

## 反映と検証の記録

| 日時 (JST) | 対象 | 結果 |
| --- | --- | --- |
| 2026-12-21 00:09 | 受入条件の照合 (4.10) | 1 から 3 は適合。Linux と Windows の 7 ディレクトリで 245 件が成功し、警告 0。CI (ルート 9b421f77) は全ジョブ成功。4 と 5 は部分適合 (記録関数をモックし、振り分け関数を直接呼ぶ単体テストの組み合わせ) |
| 2026-12-21 00:09 | 簡易 ADR の最終確認 (4.10) | LADR-001 から LADR-005 は Q-001 から Q-015 の最終回答と一致。LADR-002 の「実際に旧セッションとして退けた全種別」は、Q-003 の問いと案 A の図のとおり採用判定が 0 の場合に限るため、FLOW_CONTROL の記録は範囲外で、backlog の BL-002 に分けた |
| 2026-12-21 00:09 | 残課題の整理 (4.11) | backlog に 2 件 (BL-001、BL-002) |
| 2026-12-21 00:09 | 4.10 と 4.11 の確認 | 受入条件 4 と 5 が部分適合のため、通しの試験を 4.12 として追加した。4.12 は、再編成のフェーズ 2 のコミットの後に行う |
