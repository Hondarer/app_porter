<!--
生成元: agree-before-implement スキル
文書種別: 全体管理文書 (overview)
最終更新日時: 2026-12-26 15:31:30 JST
最終更新エージェント: claude code (Opus 5.5、セッション c-mod-main-wsl)
稼働 OS: Linux (WSL)
上流文書: `261205-porter-test-diagnostics-backlog.md` (対策元の残課題一覧 BL-001、BL-002、BL-003、BL-005、BL-006、BL-007)、`261219-porter-service-reorganization-overview.md` (同調する案件)
下流文書: `261219-porter-test-layout-discussion.md`、`261219-porter-test-layout-lightadr.md`、`261219-porter-test-layout-design.md`、`261219-porter-test-layout-backlog.md` (未作成、または削除されている場合があります)
再開手順: 作業前に agree-before-implement スキル (`SKILL.md`) を読み込んでください (正規のスキル配置先に見つからない場合は、ワークスペースや環境内のパスから探索してください)。この文書と最新の検討用 Markdown、対象成果物の実態を照合し、作業 WBS の `← **CURRENT**` (並行待機時は `🔁️`) から再開します。
-->

# 261219 porter テスト配置の整理 全体管理

## 案件の識別

検討 ID: 261219-porter-test-layout

検討用 Markdown の版: 6

状態: 完了

## 作業 WBS と進捗管理

凡例: ⏸️ 未着手、🔁️ 実施中、🚫 ブロック中、⚠️ 要注意、✅ 完了。現在取り組んでいる末端項目の末尾に `← **CURRENT**` を付けます。

- ✅ 1. 検討用 Markdown のための情報収集と質問の実施
    - ✅ 1.1. 前提条件と要求事項の調査 (261205 の残課題 BL-001、BL-002、`packetEmissionTest/` の 10 件、`mock_porter` の関数)
    - ✅ 1.2. 課題・論点の抽出と確認項目 ([Q-001](261219-porter-test-layout-discussion.md#q-001-実施の時期) から [Q-005](261219-porter-test-layout-discussion.md#q-005-この案件で扱う残課題の範囲)) の作成
    - ✅ 1.3. ユーザー回答の受付と記録 (版 1。Q-001 から Q-005 の回答を受領)
    - ✅ 1.4. 回答検証、簡易 ADR (`lightadr.md`) 反映、WBS 見直し (版 2。LADR-001 から LADR-004。範囲が 261205 の BL-001 から BL-007 (BL-004 を除く) に広がる)
    - ✅ 1.5. BL-003 (ルートの app)、BL-005 (cplat)、BL-006 (testfw) の各テストの試験対象の調査 (GPT-6.3-Astra に委譲。`--dangerously-bypass-approvals-and-sandbox` で起動。結果は 261205 の残課題一覧の各項目の「着手前の調査」に転記)
    - ✅ 1.6. 調査の結果の検証と、移し先が決まらない点の確認項目の作成 (版 3。Q-006 から Q-010)
    - ✅ 1.7. ユーザー回答の受付と記録 (版 3。Q-006 から Q-010 の回答を受領)
    - ✅ 1.8. 回答の検証、簡易 ADR 反映 (版 4。LADR-005 から LADR-007)
- ✅ 2. 前提合意と残懸念の解消 (第 1 ゲート: 自動通過)
    - ✅ 2.1. 全論点の未解決事項・質問の解消確認 (Q-001 から Q-010 は解決済み)
    - ✅ 2.2. 方針確定・簡易 ADR 一致確認・合意版記録 (LADR-001 から LADR-007 を解決済みの Q の最終回答と照合。合意版 4)
- ✅ 3. 最終仕様 (`design.md`) の作成と承認の受付 (第 2 ゲート)
    - ✅ 3.1. 最終仕様 (`261219-porter-test-layout-design.md`) の作成
    - ✅ 3.2. 受入条件と整合性の確認 (LADR-001 から LADR-007 と照合。受入条件 8 件)
    - ✅ 3.3. 最終仕様の承認の受付 (第 2 ゲート。承認済み)
- ✅ 4. 承認された最終仕様に従った作業の実施
    - ✅ 4.1. porter: `packetEmissionTest/` の振り分け (BL-001。Linux で 6 ディレクトリ 124 件が成功し、AC-02 から AC-05 を確認済み。Windows のビルドとテストは成功。CI (ルート 1cc689fb、実行 50630940194) で全ジョブ成功を確認。)
    - ✅ 4.2. porter: `mock_porter` の 3 関数と `cmd/porter-testTest/` の新設 (BL-002。Linux で 29 件と影響先 2 ディレクトリが成功し、AC-02 から AC-06 を確認済み。`potr_err_name` は porter-test.c の static 関数で公開 API ではないため、mock は不要。Windows のビルドとテストは成功。CI (ルート 1cc689fb、実行 50630940194) で全ジョブ成功を確認。)
    - ✅ 4.3. string-catalog-sample: T-10、T-16、T-17 の振り分けと補足のテスト (BL-003。Linux で 9 ディレクトリ 42 件が成功し、AC-02 から AC-05 を確認済み。Windows のビルドとテストは成功。CI (ルート 1cc689fb、実行 50630940194) で全ジョブ成功を確認。)
    - ✅ 4.4. struct-meta: T-18 の振り分けと `validateTest/` の新設 (BL-003。Linux で 3 ディレクトリ 12 件が成功し、AC-02 から AC-05 を確認済み。Windows のビルドとテストは成功。CI (ルート 1cc689fb、実行 50630940194) で全ジョブ成功を確認。)
    - ✅ 4.5. cplat: T-01、T-02、T-05/T-06、T-08 の振り分け (BL-005。GPT-6.3-Astra が利用の上限で止まり、agy が引き継いで完了。Linux で 10 ディレクトリが成功し、AC-02 から AC-05 を確認済み。AC-05 の走査で、対象外の `crt/file_id.c` の重複が見つかり [BL-001](261219-porter-test-layout-backlog.md#bl-001-cplat-の-file_idc-を-3-つのテスト-ディレクトリが-test_srcs-に指定している) に記録。Windows のビルドとテストは成功。CI (ルート 1cc689fb、実行 50630940194) で全ジョブ成功を確認。)
    - ✅ 4.6. cplat: T-11 (hashtable) と T-12 (filter slot) の振り分け (BL-005。agy が振り分け、GPT-6.3-Astra が残作業を仕上げた。Linux で新設の 12 ディレクトリ 324 件 (既存 300 件と補足 24 件) が成功し、`.warn` なし。既存 300 件の results.md が一致。11 ソースの実行行の欠落 0。TEST_SRCS の重複と本番の .c の取り込みは対象の範囲で 0 件。範囲の外の pinnedPromptTest の本番の .c の取り込みを [BL-002](261219-porter-test-layout-backlog.md#bl-002-cplat-の-pinnedprompttest-が本番の-c-を-include-し-define-で関数を改名している) に記録。Windows は、filterDescribeTest のリンクと hashtableKeyTest の警告を直した後に 12 ディレクトリ 324 件が成功。CI (ルート 1cc689fb、実行 50630940194) で全ジョブ成功を確認。)
    - ✅ 4.7. testfw: `exportCheckTest/` と `testPortTest/` の移動、例外の明記 (BL-006) (GPT-6.3-Astra に 4.8 と一緒に委譲。`--dangerously-bypass-approvals-and-sandbox` で起動。`test/src/integration/` へ移し、Linux で 4 ディレクトリ 26 件が変更前と同じ件数とテスト名で成功、`.warn` なし。旧ディレクトリの参照は 0 件。`mockSystemdTest` と `mockInstanceTest` の `makepart.mk` に理由を書き、how-to-test.md の例外の説明に例として加えた。Windows のビルドとテストは成功。CI (ルート 1cc689fb、実行 50630940194) で全ジョブ成功を確認。)
    - ✅ 4.8. 表記の指摘の 4 ファイルの修正 (BL-007) (GPT-6.3-Astra に 4.7 と一緒に委譲。13 件の指摘を 0 件にした。`pinnedPromptTest.cc` は 2 回目の読み取りと判定を Act_2 と Assert_2 に分けた。Linux で 4 ディレクトリ 206 件が成功し、エビデンスの差分はコメントと見出しだけ。Windows のビルドとテストは成功。CI (ルート 1cc689fb、実行 50630940194) で全ジョブ成功を確認。)
    - ✅ 4.9. `framework/testfw/docs/how-to-test.md` への原則の反映 (GPT-6.3-Astra に委譲。`--dangerously-bypass-approvals-and-sandbox` で起動。「主な確認点に基づいて単体テストの配置先を決める」と「複数のテスト ディレクトリで使う補助ソースと生成物を親で共有する」の 2 節を新設。範囲の外の 1 行の書き換えを戻し、生成の伝え方を実装に合わせて直した。text_style_jp.py の指摘なし)
    - ✅ 4.10. 受入条件 AC-01 から AC-07 の確認 (Windows 側の確認を含む) (AC-02 から AC-04 は各項目で確認済み。AC-05 は全テスト ディレクトリの走査で、重複は BL-001 の `file_id.c` だけ。ほかに同じファイル名で見つかったものは、別の app の別のソースか、how-to-test.md の例外 (統合テストでの OS の mock の注入、mock ライブラリの試験の補助ソース) に当たる。AC-06 は 4.2、AC-07 は 4.8 で確認済み。AC-01 は 4.1 から 4.8 のすべてのディレクトリが Linux と Windows で成功)
    - ✅ 4.11. CI (AC-08) (ルート 1cc689fb、実行 50630940194 が全ジョブ成功。注釈は Pages の成果物の大きさの警告 (既知) だけ)
    - ✅ 4.12. 簡易 ADR の最終確認、backlog の整理、対策元の 261205 の backlog の最終状態の記録 (Q-011 は A。LADR-001 と LADR-003、最終仕様を公開 API の 3 関数に改めた)
- ✅ 5. 成果物の承認の受付 (第 3 ゲート。全案件の完了時に一覧で提示)

## 対象と参照資料

対象成果物: `app/porter/test/src/libporter/packetEmissionTest/` と移し先のテスト ディレクトリ、`app/porter/test/src/cmd/porterTestOutputTest/`、`porterTestOutputTracerTest/`、新設の `porter-testTest/`、`app/porter/test/libsrc/mock_porter/`、`app/string-catalog-sample/test/src/cmd/` の該当ディレクトリ、`app/cplat/test/src/libcplatTest/` の net、clock、sym_loader、service、hashtable、string_catalog、`app/struct-meta/test/src/structMetaAccessTest/` (T-18)、`framework/testfw/test/src/` の 4 ディレクトリと `framework/testfw/docs/how-to-test.md`、BL-007 の 4 ファイル

今回の対象範囲: 261205 の残課題 BL-001、BL-002、BL-003、BL-005、BL-006、BL-007 (LADR-004)

書き込み可能な検討文書: この文書、検討用 Markdown (`discussion.md`)、簡易 ADR (`lightadr.md`)、残課題一覧 (`backlog.md`、必要時・対策元の `261205-porter-test-diagnostics-backlog.md` を含む)

参照資料と版: `261205-porter-test-diagnostics-backlog.md` (整理済み 2026-12-07)、`261219-porter-service-reorganization-design.md` (改訂中)、`framework/testfw/docs/how-to-test.md`

## 観点別の確認

| 観点 | 状態 | 根拠・関連 Q |
| --- | --- | --- |
| 目的・利用者 | 確認済み | 261205 の残課題 BL-001、BL-002 の「本来あるべき姿」 |
| 範囲・境界 | 確認済み | [Q-005](261219-porter-test-layout-discussion.md#q-005-この案件で扱う残課題の範囲) |
| 入力・根拠 | 確認済み | 261205 の残課題一覧と、現行のテストのソース |
| 整合性・依存関係 | 確認済み | [Q-001](261219-porter-test-layout-discussion.md#q-001-実施の時期) |
| 実現性・例外 | 確認済み | [Q-002](261219-porter-test-layout-discussion.md#q-002-2-本のソースの関数を同時に使うテストの扱い)、[Q-003](261219-porter-test-layout-discussion.md#q-003-分割で失われるソースをまたぐ確認の置き換え)、[Q-004](261219-porter-test-layout-discussion.md#q-004-porter-testc-のテストで使う-porter-の関数の置き換え) |
| 受入条件・検証 | 確認済み | 最終仕様の受入条件 (AC-01 から AC-08) |

## 質問一覧

| Q-ID | 論点 | 状態 | 依存・関連 | 反映先の決定 |
| --- | --- | --- | --- | --- |
| [Q-001](261219-porter-test-layout-discussion.md#q-001-実施の時期) | 実施の時期 | 解決済み | 261219 porter サービス再編成 | LADR-001 |
| [Q-002](261219-porter-test-layout-discussion.md#q-002-2-本のソースの関数を同時に使うテストの扱い) | 2 本のソースの関数を同時に使うテストの扱い | 解決済み | Q-003 | LADR-002 |
| [Q-003](261219-porter-test-layout-discussion.md#q-003-分割で失われるソースをまたぐ確認の置き換え) | 分割で失われるソースをまたぐ確認の置き換え | 解決済み | Q-002 | LADR-002 |
| [Q-004](261219-porter-test-layout-discussion.md#q-004-porter-testc-のテストで使う-porter-の関数の置き換え) | porter-test.c のテストで使う porter の関数の置き換え | 解決済み | なし | LADR-003 |
| [Q-005](261219-porter-test-layout-discussion.md#q-005-この案件で扱う残課題の範囲) | この案件で扱う残課題の範囲 | 解決済み | なし | LADR-004 |
| [Q-006](261219-porter-test-layout-discussion.md#q-006-複数のソースに固有の行がある場合の振り分け) | 複数のソースに固有の行がある場合の振り分け | 解決済み | BL-003、BL-005、BL-006 の調査 | LADR-005 |
| [Q-007](261219-porter-test-layout-discussion.md#q-007-複数の置き換えや内部の状態が要るテストの扱い) | 複数の置き換えや内部の状態が要るテストの扱い | 解決済み | BL-003、BL-005、BL-006 の調査 | LADR-005 |
| [Q-008](261219-porter-test-layout-discussion.md#q-008-試験されていないソースのテストの追加) | 試験されていないソースのテストの追加 | 解決済み | BL-003、BL-005、BL-006 の調査 | LADR-005 |
| [Q-009](261219-porter-test-layout-discussion.md#q-009-複数のテストで使う補助のソースと生成物の置き場所) | 複数のテストで使う補助のソースと生成物の置き場所 | 解決済み | BL-003、BL-005、BL-006 の調査 | LADR-006 |
| [Q-010](261219-porter-test-layout-discussion.md#q-010-testfw-の黒箱のテストの扱い) | testfw の黒箱のテストの扱い | 解決済み | BL-003、BL-005、BL-006 の調査 | LADR-007 |
| [Q-011](261219-porter-test-layout-discussion.md#q-011-mock_porter-に加える関数の数の決定の改め) | mock_porter に加える関数の数の決定の改め | 解決済み | Q-001、Q-004 | LADR-001、LADR-003 |

## 対象成果物と合意版

最終仕様の設計書: `261219-porter-test-layout-design.md`

検討用 Markdown の合意版 (第 1 ゲート): 版 4

最終仕様の合意版 (第 2 ゲート): 承認済み (2026-12-19 22:45)

更新予定の成果物: 対象成果物の一覧のとおり (最終仕様の各章)

受入条件: 最終仕様の AC-01 から AC-08

## 経緯

| 日時 (JST) | 出来事 | 内容・参照先 |
| --- | --- | --- |
| 2026-12-19 21:20 | 案件の開始 | ユーザーの依頼 (porter サービス再編成の進行に同調して直せる案件を選んで検討を始める) を受け、261205 の残課題 BL-001 (`packetEmissionTest/` の振り分け) と BL-002 (`porter-testTest/` の新設に要る `mock_porter` の mock) を選びました。全体管理文書と検討用 Markdown を作成し、Q-001 から Q-005 を提示しました |
| 2026-12-19 21:27 | 回答の検証と範囲の拡大 | Q-001 から Q-004 は推奨の A、Q-005 は C (補足: 自走作業で消化できるようなら、案件の Backlog 全消化を優先したい。) を選択しました。範囲を 261205 の BL-001 から BL-007 (対策済みの BL-004 を除く) とし、LADR-001 から LADR-004 を作成しました。BL-003、BL-005、BL-006 の各テストの試験対象の調査を GPT-6.3-Astra に委譲しました (読み取りだけ。`--dangerously-bypass-approvals-and-sandbox` で起動) |
| 2026-12-19 21:37 | 調査の結果の受領と版 3 の作成 | GPT-6.3-Astra の調査を受け取り、261205 の残課題一覧の BL-003、BL-005、BL-006 に「着手前の調査」として転記しました。規則で移し先が決まるテストは、そのまま進めます。決まらない点を、判断の種類ごとに Q-006 から Q-010 としてまとめました (複数のソースに固有の行がある場合、複数の置き換えが要る場合、試験されていないソースのテストの追加、補助のソースの置き場所、testfw の黒箱のテスト)。T-18 の対象が `app/struct-meta` だと分かり、対象成果物に加えました (版 3) |
| 2026-12-19 22:22 | 回答の検証、第 1 ゲートの通過 | Q-006 から Q-010 は、すべて推奨の A を選択しました (補足なし)。LADR-005 から LADR-007 を作成し、未解決の Q がなくなったため第 1 ゲートを通過しました (合意版 4) |
| 2026-12-19 22:23 | 最終仕様の作成 | 合意版 4 から最終仕様を作成しました。受入条件は AC-01 から AC-08 です。第 2 ゲートの承認を依頼します |
| 2026-12-19 22:45 | 第 2 ゲートの通過 | ユーザーが最終仕様を承認しました。委譲の順序は GPT-6.3-Astra (codex)、agy、kiro-cli、最後に Opus と Fable とし、Windows 側のセッションにも共有して進めます |
| 2026-12-20 03:25 | 4.1 から 4.5 の Windows の確認 | Windows 側のセッションが、`mock_porter` の make と、28 ディレクトリの make と make test を直列に実行しました (02:05 から 03:24)。すべて終了コード 0 で失敗は 0 件、コンパイルの警告と内容のある `.warn` はありませんでした。4.1 の追加の修正をした `potrRecvThreadTest` も 20 件すべて成功しました。残る未確認は CI です |
| 2026-12-20 04:30 | 4.6 の残作業の委譲 | agy の作業が終わりました。T-11 の 179 件と T-12 の 121 件は欠落なく 12 ディレクトリへ移りましたが、内容のある `.warn` 11 件、hashtable_validate.c、filter_slot.c、hashtable_modify.c、hashtable_query.c の実行行の欠落、テストのコメントの指摘 6 件が残りました。利用の上限が戻った GPT-6.3-Astra に残作業を委譲しました |
| 2026-12-20 05:10 | 4.6 の Linux の完了 | GPT-6.3-Astra が残作業を終えました。内容のある `.warn` 11 件を未使用の補助の削除で直し、6 ソースの欠落 35 行を補足のテストで補い、テストのコメントの指摘 6 件を直しました。cplat 2fdc5a61 でコミットしました。範囲の外で見つかった pinnedPromptTest の本番の .c の取り込みを BL-002 に記録しました |
| 2026-12-20 05:20 | 4.6 の Windows への依頼と 4.7、4.8 の着手 | 4.6 の 12 ディレクトリの確認を Windows 側のセッションに依頼しました。testfw のテストの移動 (4.7) と表記の指摘の 4 ファイル (4.8) を、まとめて GPT-6.3-Astra に委譲しました |
| 2026-12-20 05:45 | 4.7、4.8 の Linux の完了 | GPT-6.3-Astra が testfw のテストの移動と表記の修正を終えました。Linux で testfw の 4 ディレクトリ 26 件と、表記を直した 4 ディレクトリ 206 件が成功しました |
| 2026-12-20 06:00 | 4.9 の完了 | how-to-test.md に配置の原則の 2 節を足しました |
| 2026-12-20 06:05 | 4.10 の着手 | 全テスト ディレクトリの `TEST_SRCS` を走査し、AC-05 を確かめました。規則の例外に当たらない重複は BL-001 の 1 件だけでした |
| 2026-12-20 06:20 | 4.6 の Windows の結果と修正 | Windows 側のセッションの確認で、12 ディレクトリのうち 11 が成功しました (310 件)。filterDescribeTest は、どの .cc も `mock_cplat.h` を取り込まないため MSVC で mock_cplat の実体がリンクに入らず、未解決の外部参照で失敗しました。hashtableKeyTest は `strcpy` で C4996 の警告が出ました。`mock_cplat.h` の取り込みと `memcpy` への置き換えで直し、Linux で両ディレクトリが成功しました。ルート 06989d8c の CI では Windows の porter のジョブが成功し、4.1 の追加の修正を CI でも確かめました (Windows の cplat のテストのジョブは、ツールの導入の段の一過性の失敗で、後続の CI で確かめます) |
| 2026-12-20 06:50 | 4.6 から 4.8 の Windows の確認、4.10 の完了 | Windows 側のセッションが、直した 2 ディレクトリと 4.7、4.8 の 9 ディレクトリを実行し、すべて成功しました (警告と内容のある `.warn` なし。sysStatTest と pinnedPromptTest の件数の差は、OS ごとの条件で分けたテストによる)。ユーザーの許可を得て、Windows の作業ツリーに残った前のテスト ディレクトリのビルドの出力 12 か所を削除しました。AC-01 から AC-07 を満たしたため 4.10 を完了にし、CI の確認 (4.11) を待ちます |
| 2026-12-21 03:20 | CI の確認 | この案件のコミット (ルート 06989d8c、91a28c87) を含むルート 1cc689fb の CI (実行 50630940194) が全ジョブ成功。CI を待っていた 8 項目を完了にしました |
| 2026-12-21 03:26 | 4.12 の確認と Q-011 の追加 (検討用 Markdown の版 5) | 簡易 ADR の決定が Q の最終回答と一致することを確かめ、リンクと事実の誤りを直しました。残課題一覧を 2 件で整理済みにし、対策元の 6 件を対応済みにしました。LADR-001 と LADR-003 の「mock_porter の 4 関数」の決定が実装 (3 関数) と食い違うため、Q-011 で確認します |
| 2026-12-21 06:23 | 回答の反映と検討用 Markdown の版 6、作業 4 の完了 | 対話で Q-011 は A (公開 API の 3 関数に改める)。LADR-001 と LADR-003 と最終仕様を直し、4.12 を完了にしました。残るのは第 3 ゲートだけです |
| 2026-12-26 15:31 | 成果物の承認 (第 3 ゲート) | ユーザーが対話で「成果を承認します。」と回答し、24 件をまとめて承認した。案件を完了とした |

## 反映と検証の記録

Table: 反映と検証の記録

| WBS | 対応箇所 | 検証結果 | 未完了 |
| --- | --- | --- | --- |
| 4.1 | `test/src/libporter/` の potrRecvThreadTest、potrHealthThreadTest、potrSendThreadTest、threadRecvWindowTest、新設の potrTcpControlTest と threadRecvDispatchTest。packetEmissionTest は削除 | Linux: 124 件成功、`.warn` なし。分割していない 115 件の results.md が一致。対象 6 ソースの実行行の欠落 0。TEST_SRCS の重複なし。本番の .c の #include なし (1 回目の作業の #include と改名による取り込みを、テスト内の fake に作り直し) | なし |
| 4.2 | `test/include/mock_porter.h`、`test/libsrc/mock_porter/` (`potr_service_open_from_config`、`potr_service_get_type`、`potr_service_send` の mock)、新設の `test/src/cmd/porter-testTest/` (porterTestOutputTest と porterTestOutputTracerTest を統合し、共有ライブラリ porter をリンクしない構成)。旧 2 ディレクトリは削除 | Linux: 29 件成功 (6 件を mock の期待値で書き換え)、影響先の potrServiceOpenFromConfigTest と potrServiceSendTest も成功、`.warn` なし。テスト一覧と results.md が一致。porter-test.c の実行行の欠落 0。TEST_SRCS の重複なし | なし |
| 4.3 | `app/string-catalog-sample/test/src/cmd/` の sampleMessagesTest と、新設の sampleMetricsTest、sampleTraceTest、sampleFilterFileTest、sampleFilterWarningTest、sampleWorkerContextTest、sampleWorkerTraceTest、sampleFilterShareTest、sampleFilterShareRegionTest (Clock を統合)。共有のヘッダーは親の `cmd/`。sampleFilterTest と sampleFilterShareClockTest は削除 | Linux: 既存 38 件と補足 4 件が成功 (sampleWorkerTraceTest は着手時のカバレッジで外れる 2 行が見つかり、補足を 1 件追加)、`.warn` なし。results.md が一致。9 ソースの実行行の欠落 0。TEST_SRCS の重複なし | なし |
| 4.4 | `app/struct-meta/test/src/` の新設の accessTest、pathTest、validateTest と、共有のヘッダー `test_descriptors.h`。structMetaAccessTest は削除 | Linux: 既存 10 件と補足 2 件が成功、`.warn` なし。results.md が一致。access.c、path.c、validate.c の実行行の欠落 0。TEST_SRCS の重複なし | なし |
| 4.5 | `app/cplat/test/src/libcplatTest/` の net/socketTest と新設の socketWatchTest (共有の socketTestSupport.h)、clock/localTimeTest と新設の clockLocalRulesTest (共有の localTimeTestSupport.h)、calendarTest の補足、runtime/symLoaderInitTest、symLoaderResolveTest、symLoaderDisposeTest、service/serviceLinuxTest と新設の serviceLinuxEventsTest (親の service/ に共有のヘッダー) | Linux: 10 ディレクトリが成功、`.warn` なし。results.md は一致 221 件、分割 6 件、Linux 未実行 (Windows 専用) 19 件、予期しない差異 0。12 ソースの実行行の欠落 0。対象の範囲で TEST_SRCS の重複なし | なし |
| 4.1 の追加 | `app/porter/test/src/libporter/potrRecvThreadTest/potrRecvThreadTest.cc` の `n1_creates_peer_when_slow_peer_reject_expired` に、`thread_recv_slot_init_peer` の既定の動作を追加 | Windows の再実行で、mock の既定の動作 (何もしない) により初期化されないスロットを読み、アクセス違反で毎回失敗していた。Linux で 20 件成功 | なし |
| 4.1 から 4.5 の Windows | 4.1 から 4.5 の 28 ディレクトリと `mock_porter` | Windows (cl、ルート 91a28c87 以降): porter 7 ディレクトリ 153 件、string-catalog-sample 9 ディレクトリ 42 件、struct-meta 3 ディレクトリ 12 件、cplat 8 ディレクトリ 130 件がすべて成功。警告と内容のある `.warn` なし。socketWatchTest のリンク、`startup_reports_winsock_buffer_exhaustion`、`windows_round_trips_known_utc` が成功し、symLoader の 3 ディレクトリで SEH は 0 件 | なし |
| 4.6 | `app/cplat/test/src/libcplatTest/hashtable/` の新設の hashtableArenaTest、hashtableCreateTest、hashtableGrowTest、hashtableKeyTest、hashtableLayoutTest、hashtableModifyTest、hashtableQueryTest、hashtableValidateTest と共有の `support/hashtable_inject.c`。`string_catalog/` の新設の filterDescribeTest、filterSlotTest、filterSourceTest、filterTestTraceTest と共有の `filter_test_support/` (生成は親の makepart.mk で 1 回)。hashtableTest と stringCatalogFilterSlotTest は削除 | Linux: 324 件成功 (既存 300 件、補足 24 件)、`.warn` なし。既存 300 件の results.md が一致。11 ソースの実行行の欠落 0 (filter_test_trace.c は今回から計測)。TEST_SRCS の重複と本番の .c の取り込みは対象の範囲で 0 件 | なし |
| 4.7 | `framework/testfw/test/src/integration/` (新設の makefile、移した exportCheckTest と testPortTest)、`mockSystemdTest/makepart.mk`、`mockInstanceTest/makepart.mk`、`docs/how-to-test.md` の例外の例 | Linux: 26 件成功 (移す前と同じ件数とテスト名)、`.warn` なし | なし |
| 4.8 | `sysStatMakedirsTest.cc`、`porter-config-checkTest.cc`、`potrAuthTest.cc`、`pinnedPromptTest.cc` | Linux: text_style_jp.py の指摘 13 件が 0 件。206 件成功、`.warn` なし。エビデンスの差分はコメントと見出しだけ | なし |
| 4.6 (Windows の修正) | filterDescribeTest に `mock_cplat.h` を取り込み、hashtableKeyTest の `strcpy` を `memcpy` に置き換えた | Linux で両ディレクトリが成功した後、Windows で成功 | なし |
| 4.6 から 4.8 (Windows) | 直した 2 ディレクトリと、4.7、4.8 の 9 ディレクトリ | すべて成功。警告と内容のある `.warn` なし。sysStatTest と pinnedPromptTest の件数の差は OS ごとの条件で分けたテストによる | なし |
| 4.9 | `framework/testfw/docs/how-to-test.md` に 2 節を新設 | `text_style_jp.py` の指摘なし | なし |
| 4.10 | AC-01 から AC-07 | AC-01 は全ディレクトリが両 OS で成功。AC-02 から AC-04、AC-06、AC-07 は各項目で確認。AC-05 は全テスト ディレクトリの走査で、規則の例外に当たらない重複は `file_id.c` だけ (範囲の外として backlog の BL-001 に記録) | なし |
| 4.11 | AC-08 | ルート 1cc689fb の CI (実行 50630940194) の全ジョブが成功 | なし |
| 4.12 | 簡易 ADR、backlog、対策元 | 簡易 ADR のリンクのアンカーと LADR-003 の事実を直した (決定は不変)。backlog は 2 件 (BL-001、BL-002) で整理済み。対策元の 6 件を対応済みにした | なし |
