<!--
生成元: agree-before-implement スキル
文書種別: 全体管理文書 (overview)
最終更新日時: 2026-12-05 16:02:58 JST
最終更新エージェント: claude code (Fable 5.2) / セッション ID: session_01KJc53R2XfgT46ezF35ydEq
稼働 OS: Linux (WSL)
上流文書: 対策元の残課題一覧 `../../../../general/docs/prompts/current/261130-consumable-backlog-items-phase2-backlog.md` (BL-002)、`../../../../general/docs/prompts/current/261203-past-backlog-inventory-backlog.md` (BL-023)、`261203-past-backlog-inventory-backlog.md` (BL-012)。削除されている場合があります。
下流文書: `261205-porter-test-diagnostics-discussion.md` (検討用 Markdown)、`261205-porter-test-diagnostics-lightadr.md` (簡易 ADR)、`261205-porter-test-diagnostics-design.md` (最終仕様)、`261205-porter-test-diagnostics-backlog.md` (残課題一覧)。未作成の場合や、削除されている場合があります。
再開手順: このファイルを開いたエージェントは、作業の前に agree-before-implement スキルを読み込んでください。この文書と、ユーザーが編集した最新の検討用 Markdown を読み直し、作業 WBS の `← **CURRENT**` の項目から再開します。最終更新エージェントのセッション情報や稼働 OS・最終更新日時が参照可能であれば再開時のコンテキストや環境差分の把握に利用し、別エージェントや別環境・別 OS からの引き継ぎ、担当変更によりセッションが見つからない場合も異常とせず、文書の記載から継続してください。`← **CURRENT**` の項目は処理が中止された項目である場合があり、どこまで進んでいたかは文書だけでは分かりません。対象成果物の内容を確認して実施済みの範囲を特定してから、作業を再開してください。`← **CURRENT**` がなく、作業 WBS がすべて完了 (✅) であれば、この案件の合意フローは完了しています。
-->

# 261205 porter テストの命名と診断 全体管理

ファイル名: `261205-porter-test-diagnostics-overview.md`

この文書は、案件の識別、作業 WBS、対象範囲、確認状況、経緯を管理します。質問と回答の本文は検討用 Markdown (`261205-porter-test-diagnostics-discussion.md`) に、決定事項は簡易 ADR (`261205-porter-test-diagnostics-lightadr.md`) に記載し、この文書には重複して記載しません。

## 案件の識別

検討 ID: 261205-porter-test-diagnostics

検討用 Markdown の版: 2

状態: 検討中

## 作業 WBS と進捗管理

小項目 (末端項目) 1 件ごとに、着手直前と完了直後にこの文書を更新します。決定事項は簡易 ADR に、見送り事項や範囲外の気付きは残課題一覧 (`261205-porter-test-diagnostics-backlog.md`) に記録します。対策元の 3 つの残課題一覧の状態と経緯も、進行に応じて随時更新します。

項目 4 の作業対象は、現時点の見込みです。Q&A の回答に応じて見直します。

凡例: ⏸️ 未着手、🔄 実施中、🚫 ブロック中、⚠️ 要注意、✅ 完了。現在取り組んでいる項目の末尾に `← **CURRENT**` を付けます。

- 🚫 1. 検討用 Markdown のための情報収集と質問の実施
    - ✅ 1.1. 前提条件と要求事項の調査 (porter のテストの命名の実数、`porterSendRecvTest.cc` の子プロセスの起動と待機、`porter-test.c` の起動の失敗の出力、`porter-bench.cc` の p7 の接続と登録。対策元の 3 項目を「検討中」へ更新し、継続案件の開始を記録)
    - ✅ 1.2. 課題・論点の抽出と確認項目 ([Q-001](261205-porter-test-diagnostics-discussion.md#q-001-命名を直す範囲) から [Q-006](261205-porter-test-diagnostics-discussion.md#q-006-p7-の原因調査の実行環境)) の作成
    - 🚫 1.3. Q&A ターンごとのユーザー回答の受付と記録。停止理由: 全件の走査で見つかった命名の形について追加した [Q-007](261205-porter-test-diagnostics-discussion.md#q-007-ハイフンを含むコマンドのテストの名前) から [Q-010](261205-porter-test-diagnostics-discussion.md#q-010-例示用のテストの名前) の回答待ち ← **CURRENT**
    - 🚫 1.4. 回答に基づく前提・制約の検証、簡易 ADR への決定事項の反映、WBS の見直し、対策元の残課題一覧への合意方針の反映 (簡易 ADR の LADR-001 から LADR-006 と、対策元の 3 項目への合意方針の反映は実施済み。停止理由: 全件の走査で、[Q-001](261205-porter-test-diagnostics-discussion.md#q-001-命名を直す範囲) の時点で件数を示していない 3 種類の形 (ハイフンを含む名前、先頭が大文字のスイート名、名前が適合していて複数のスイートを持つファイル) が見つかり、不適合として直すかどうかの判断が回答の範囲を超えるため。[Q-002](261205-porter-test-diagnostics-discussion.md#q-002-命名の規則の明記) で明記する規則の文面にも影響する。追加の Q の文案を統括へ報告済みで、ユーザーの判断待ち)
- ⏸️ 2. 前提合意と残懸念の解消 (第 1 ゲート: 最終仕様作成への着手)
    - ⏸️ 2.1. 全論点に対する未解決事項および質問の解消確認
    - ⏸️ 2.2. 方針・前提条件の合意確定
- ⏸️ 3. 最終決定事項 (最終仕様) の作成と承認の受付
    - ⏸️ 3.1. `261205-porter-test-diagnostics-design.md` の作成 (対策元の 3 項目の状態を「対応中」へ更新)
    - ⏸️ 3.2. 最終仕様における受入条件と整合性の確認
    - ⏸️ 3.3. 対話セッションにおける最終仕様の承認の受付 (第 2 ゲート)
- ⏸️ 4. 承認された最終仕様に従った作業の実施
    - ⏸️ 4.1. テストのファイル名、スイート名、ディレクトリ名の変更 (`app/porter/test/src/integration/porterSendRecvTest/tcp_allocation_failure_test.cc` と、[Q-001](261205-porter-test-diagnostics-discussion.md#q-001-命名を直す範囲) の回答で加わる対象。サブ手順の名前と参照元の更新を含む)
    - ⏸️ 4.2. 命名の規則の正本への記載 ([Q-002](261205-porter-test-diagnostics-discussion.md#q-002-命名の規則の明記) の回答で実施する場合。`framework/testfw/docs/how-to-test.md`)
    - ⏸️ 4.3. 結合テストの子プロセスの診断の改善 (`app/porter/test/src/integration/` の該当のテスト。[Q-003](261205-porter-test-diagnostics-discussion.md#q-003-待ち受けの失敗の診断の範囲) と [Q-004](261205-porter-test-diagnostics-discussion.md#q-004-子プロセスの出力を示す処理の置き場所) の回答に従う)
    - ⏸️ 4.4. `porter-bench` の p7 の失敗の診断の分離と原因の調査 (`app/porter/prod/src/cmd/porter-bench/porter-bench.cc`。[Q-005](261205-porter-test-diagnostics-discussion.md#q-005-p7-の失敗への対処の範囲) と [Q-006](261205-porter-test-diagnostics-discussion.md#q-006-p7-の原因調査の実行環境) の回答に従う)
    - ⏸️ 4.5. 正本ドキュメントおよびコード コメントへの永続的知見の反映
    - ⏸️ 4.6. porter の Linux の局所ビルドと局所テスト、`.warn` の確認、機械的検証 (`text_style_jp.py`、clang-format)
    - ⏸️ 4.7. Windows の確認 (CI、または Windows 側のセッションへの依頼)
    - ⏸️ 4.8. 受入条件への適合確認
    - ⏸️ 4.9. 簡易 ADR の最終確認
    - ⏸️ 4.10. 残課題一覧の再構築と整理、対策元の 3 項目の最終状態の確定
- ⏸️ 5. 成果物の承認の受付 (第 3 ゲート)
    - ⏸️ 5.1. 成果物・検証結果・残課題の提示
    - ⏸️ 5.2. 対話セッションにおける成果物の承認の受付

## 対象と参照資料

対象成果物: `app/porter/test/src/` のテスト (命名と子プロセスの診断)、`app/porter/prod/src/cmd/porter-bench/porter-bench.cc`。回答しだいで、`framework/testfw/docs/how-to-test.md`、`framework/testfw` のプロセス制御、`app/porter/prod/src/cmd/porter-test/porter-test.c`、`app/porter/bin/interop_matrix.py`、`app/porter/docs/interop-test.md` も対象になります。

今回の対象範囲: 次の 3 項目です。

- `app/general/docs/prompts/current/261130-consumable-backlog-items-phase2-backlog.md` の BL-002 (テストのファイル名とスイート名の命名)
- `app/general/docs/prompts/current/261203-past-backlog-inventory-backlog.md` の BL-023 (結合テストで待ち受けの失敗の理由が出ない)
- `app/porter/docs/prompts/current/261203-past-backlog-inventory-backlog.md` の BL-012 (`porter-bench` の p7 の接続・登録の失敗)

同じ棚卸しの BL-020 (`porter-test` の一時ファイルのパスの固定長の配列) は、cplat の一時ファイルの API と Windows の長いパスの扱いに連動するため、この案件の対象外です。

書き込み可能な検討文書: この文書、検討用 Markdown (`261205-porter-test-diagnostics-discussion.md`)、簡易 ADR (`261205-porter-test-diagnostics-lightadr.md`)

参照資料と版: ルート 6284ce14、porter 93bb7ca、testfw 7d70776 (2026-12-05 の作業ツリー)。規範は `framework/testfw/docs/how-to-test.md` の「ディレクトリ名を対象ソースに一致させる」と「テスト ファイルとスイート名を一致させる」です。

着手の時期: この文書は、次のイテレーションに向けて先行して作成しました。実装の着手は、いまのイテレーション (案件 261205-makefw-windows-long-path と 261205-blank-line-migration) の完了後です。

自走の前提: 特別な実機、管理者権限、別のユーザー、外部への送信は要りません。Linux (WSL) の局所ビルドと局所テストで、命名の変更、結合テストの診断、p7 の診断の分離を確かめられます。Windows の確認は、CI か、Windows 側のセッションへの依頼で行います。p7 の失敗の過去の記録は Windows が 3 回、Linux が 1 回のため、原因の調査を Windows でも行うかを [Q-006](261205-porter-test-diagnostics-discussion.md#q-006-p7-の原因調査の実行環境) で確認します。

並行する案件との書き込み先の関係:

- 書き込み先は porter のサブモジュールが中心で、進行中の案件 261204-managed-system (cplat の `process.c` など) とは重なりません。
- [Q-002](261205-porter-test-diagnostics-discussion.md#q-002-命名の規則の明記) で規則を明記する場合は、`framework/testfw/docs/how-to-test.md` を変えます。同じ文書を変えるほかの案件がある場合は、その文書への書き込みを直列にします。
- [Q-004](261205-porter-test-diagnostics-discussion.md#q-004-子プロセスの出力を示す処理の置き場所) で testfw の共通の機能を選んだ場合は、`framework/testfw` のプロセス制御 (`include/processController.h` と実装) を変えます。testfw を変えるほかの案件 (案件 261205-service-dispatcher-testfw-mock など) とは別のファイルですが、testfw のコミットの順序を統括が調整します。

## 観点別の確認

| 観点 | 状態 | 根拠・関連 Q |
| --- | --- | --- |
| 目的・利用者 | 確認済み | テストを書く開発者とエージェントが名前の規則を推測でき、結合テストと性能測定の失敗の原因を出力から特定できるようにします (対策元の 3 項目の記載) |
| 範囲・境界 | 未解決 | 診断の範囲は [Q-003](261205-porter-test-diagnostics-discussion.md#q-003-待ち受けの失敗の診断の範囲) と [Q-004](261205-porter-test-diagnostics-discussion.md#q-004-子プロセスの出力を示す処理の置き場所)、p7 の範囲は [Q-005](261205-porter-test-diagnostics-discussion.md#q-005-p7-の失敗への対処の範囲) の回答で確認済みです。命名の範囲は、[Q-001](261205-porter-test-diagnostics-discussion.md#q-001-命名を直す範囲) の回答 (porter、cplat、ルートの app) の後の全件の走査で、質問の時点で件数を示していない 3 種類の形が見つかり、不適合として直すかどうかが未解決です (簡易 ADR の LADR-001 の「得られた事実」) |
| 入力・根拠 | 確認済み | 2026-12-05 の作業ツリーで、対象のコードと規範を確認しました (検討用 Markdown の各 Q の Context) |
| 整合性・依存関係 | 未解決 | 規則を明記することは [Q-002](261205-porter-test-diagnostics-discussion.md#q-002-命名の規則の明記) の回答で確認済みです。明記する文面 (lowerCamelCase で末尾に `Test`) と、ハイフンを含むコマンドのテストの名前、`how-to-test.md` の 161 行目が例に挙げる `static-access/` との整合が未解決です |
| 実現性・例外 | 確認済み | [Q-005](261205-porter-test-diagnostics-discussion.md#q-005-p7-の失敗への対処の範囲) と [Q-006](261205-porter-test-diagnostics-discussion.md#q-006-p7-の原因調査の実行環境) の回答 (Linux と Windows で反復し、再現しない場合は診断を追加済みで再発待ちとして残課題一覧に記録) |
| 受入条件・検証 | 未解決 | p7 の完了の基準は [Q-005](261205-porter-test-diagnostics-discussion.md#q-005-p7-の失敗への対処の範囲) の回答で確認済みです。命名の受入条件は、直す範囲が確定した後に最終仕様で確定します |

## 質問一覧

各 Q の本文は検討用 Markdown にあります。

| Q-ID | 論点 | 状態 | 依存・関連 | 反映先の決定 |
| --- | --- | --- | --- | --- |
| [Q-001](261205-porter-test-diagnostics-discussion.md#q-001-命名を直す範囲) | 命名を直す範囲 | 解決済み | Q-002 | LADR-001 (範囲の一部が未決定) |
| [Q-002](261205-porter-test-diagnostics-discussion.md#q-002-命名の規則の明記) | 命名の規則の明記 | 解決済み | Q-001 | LADR-002 |
| [Q-003](261205-porter-test-diagnostics-discussion.md#q-003-待ち受けの失敗の診断の範囲) | 待ち受けの失敗の診断の範囲 | 解決済み | Q-004 | LADR-003 |
| [Q-004](261205-porter-test-diagnostics-discussion.md#q-004-子プロセスの出力を示す処理の置き場所) | 子プロセスの出力を示す処理の置き場所 | 解決済み | Q-003 | LADR-004 |
| [Q-005](261205-porter-test-diagnostics-discussion.md#q-005-p7-の失敗への対処の範囲) | p7 の失敗への対処の範囲 | 解決済み | Q-006 | LADR-005 |
| [Q-006](261205-porter-test-diagnostics-discussion.md#q-006-p7-の原因調査の実行環境) | p7 の原因調査の実行環境 | 解決済み | Q-005 | LADR-006 |
| [Q-007](261205-porter-test-diagnostics-discussion.md#q-007-ハイフンを含むコマンドのテストの名前) | ハイフンを含むコマンドのテストの名前 | 未回答 | Q-001、Q-002 | 未反映 |
| [Q-008](261205-porter-test-diagnostics-discussion.md#q-008-先頭が大文字のスイート名) | 先頭が大文字のスイート名 | 未回答 | Q-001、Q-002 | 未反映 |
| [Q-009](261205-porter-test-diagnostics-discussion.md#q-009-複数のスイートを持つファイルの分割) | 複数のスイートを持つファイルの分割 | 未回答 | Q-001 | 未反映 |
| [Q-010](261205-porter-test-diagnostics-discussion.md#q-010-例示用のテストの名前) | 例示用のテストの名前 | 未回答 | Q-001、Q-002、Q-007 | 未反映 |

## 対象成果物と合意版

最終決定事項 (最終仕様) の設計書: `261205-porter-test-diagnostics-design.md`

検討用 Markdown の合意版 (第 1 ゲート): 未確定 (残懸念なし確認時に確定)

最終仕様 (design.md) の合意版 (第 2 ゲート): 未承認

更新予定の成果物: 未確定 (作業 WBS の項目 4 が現時点の見込み)

受入条件: 未確定

## 経緯

| 日時 (JST) | 出来事 | 内容・参照先 |
| --- | --- | --- |
| 2026-12-05 08:30 | 案件の開始 | 次のイテレーションに向けて、統括の指示で全体管理文書と検討用 Markdown を先行して作成。実装の着手は、いまのイテレーションの完了後 |
| 2026-12-05 09:13 | ユーザーの回答の記録 | Q-001 は C (推奨は A。cplat とルートの app の不適合も直す)、Q-006 は B (推奨は A。Windows 側のセッションにも反復を依頼)、ほかは推奨案。cplat は案件 261204-managed-system のコミットの後、ルートの app は案件 261205-test-tag-placement とコミットの順序を調整する。全 Q を解決済みとして記録 |
| 2026-12-05 12:40 | 簡易 ADR の作成と、対策元の残課題一覧への合意方針の反映 | `261205-porter-test-diagnostics-lightadr.md` を作成 (LADR-001 から LADR-006)。対策元の 3 項目の「継続作業での経緯と対処」に合意した方針を追記 (状態は「検討中」のまま) |
| 2026-12-05 12:45 | 作業の中断 (WBS 1.4 をブロック中に変更) | 最終仕様に載せる不適合の全件を走査した結果、質問の時点で件数を示していない 3 種類の形が見つかった。直す範囲の判断が回答の範囲を超えるため、第 1 ゲートへ進まず、最終仕様を作成していない。追加の Q の文案を統括へ報告。走査の結果は簡易 ADR の LADR-001 の「得られた事実」 |
| 2026-12-05 16:02 | 追加の Q | 最終仕様の作成の前の全件の走査で、Q-001 の時点で件数を示していなかった命名の形 (ハイフンを含むコマンドのテスト 19 ディレクトリ、先頭が大文字のスイート名 4 本、複数のスイートを持つファイル 18 本、例示用のテスト 7 本) が見つかったため、Q-007 から Q-010 を追加し、検討用 Markdown を版 2 にした。前回の報告の cplat のコマンドのテストは 12 ディレクトリ (13 ではない) |

## 反映と検証の記録

未着手。作業後の対応箇所、検証結果、未完了項目を記録します。
