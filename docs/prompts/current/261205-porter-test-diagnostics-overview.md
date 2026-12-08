<!--
生成元: agree-before-implement スキル
文書種別: 全体管理文書 (overview)
最終更新日時: 2026-12-09 06:26:23 JST
最終更新エージェント: claude code (Opus 5.5) / セッション ID: session_01KJc53QX58Mr98Ysb42caFt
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

検討用 Markdown の版: 9

状態: 完了 (第 3 ゲートで成果物を承認。今回対策しなかった項目は残課題一覧に記載)

## 作業 WBS と進捗管理

小項目 (末端項目) 1 件ごとに、着手直前と完了直後にこの文書を更新します。決定事項は簡易 ADR に、見送り事項や範囲外の気付きは残課題一覧 (`261205-porter-test-diagnostics-backlog.md`) に記録します。対策元の 3 つの残課題一覧の状態と経緯も、進行に応じて随時更新します。

項目 4 の作業対象は、最終仕様 (`261205-porter-test-diagnostics-design.md`) の ID (R は改名、S は分割、T は再構成、AC は受入条件) に対応します。最終仕様の承認の後に着手します。

凡例: ⏸️ 未着手、🔄 実施中、🚫 ブロック中、⚠️ 要注意、✅ 完了。現在取り組んでいる項目の末尾に `← **CURRENT**` を付けます。

- ✅ 1. 検討用 Markdown のための情報収集と質問の実施
    - ✅ 1.1. 前提条件と要求事項の調査 (porter のテストの命名の実数、`porterSendRecvTest.cc` の子プロセスの起動と待機、`porter-test.c` の起動の失敗の出力、`porter-bench.cc` の p7 の接続と登録。対策元の 3 項目を「検討中」へ更新し、継続案件の開始を記録)
    - ✅ 1.2. 課題・論点の抽出と確認項目 ([Q-001](261205-porter-test-diagnostics-discussion.md#q-001-命名を直す範囲) から [Q-010](261205-porter-test-diagnostics-discussion.md#q-010-例示用のテストの名前)) の作成
    - ✅ 1.3. Q&A ターンごとのユーザー回答の受付と記録 (2026-12-05 16:33 に追加の Q の回答を記録。全 Q が解決済み)
    - ✅ 1.4. 回答に基づく前提・制約の検証、簡易 ADR への決定事項の反映、WBS の見直し、対策元の残課題一覧への合意方針の反映 (簡易 ADR は LADR-001 から LADR-007。追加の Q-007 から Q-010 の回答を LADR-001、LADR-002、LADR-007 に反映し、未決定の記載を解消)
- ✅ 2. 前提合意と残懸念の解消 (第 1 ゲート: 最終仕様作成への着手)
    - ✅ 2.1. 全論点に対する未解決事項および質問の解消確認 (全 10 問が解決済み。未解決の懸念なし)
    - ✅ 2.2. 方針・前提条件の合意確定 (簡易 ADR の 7 件の決定が、解決済みの Q の回答と一致することを確認)
- ✅ 3. 最終決定事項 (最終仕様) の作成と承認の受付
    - ✅ 3.1. `261205-porter-test-diagnostics-design.md` の作成 (対策元の 3 項目の状態を「対応中」へ更新)
    - ✅ 3.2. 最終仕様における受入条件と整合性の確認 (受入条件は AC-01 から AC-20。改名の表 R-01 から R-18 と分割の表 S-01 から S-20 を、走査の結果と照合)
    - ✅ 3.3. 対話セッションにおける最終仕様の承認の受付 (第 2 ゲート) (2026-12-07 08:25 にユーザーが対話で承認)
- ✅ 4. 承認された最終仕様に従った作業の実施
    - ✅ 4.1. 命名の規則の正本への記載 (`framework/testfw/docs/how-to-test.md`。案件 261204-managed-system の testfw のコミットの後) (08:32 委譲先 (kiro opus) が完了。how-to-test.md の「テストの構成単位」に命名の規則を追記)
    - ✅ 4.2. 変更前のテストの一覧、件数、`results.md` の保存 (改名、分割、再構成の対象のテスト ディレクトリ。前後の比較に使用) (12:05 委譲先の報告で完了を確認。101 ディレクトリの変更前の一覧、件数、results.md を scratchpad/ptd-baseline に保存。3 ディレクトリは、並行で編集していた testfw の exec_test_c_cpp.sh (案件 test-hang-and-bin-test-skip) の影響で集計の段階が rc=2 で止まったが、テストは全件 PASSED)
    - ✅ 4.3. porter の改名 (R-01 から R-04、R-20 から R-24、R-61。`auth_test/data` の参照 4 ファイルの更新を含む) (10:31 委譲先が改名と参照 (auth_test/data の 4 ファイル、docs/maintenance.md) を更新。12:06 改名した 13 ディレクトリで変更前とテスト ID、判定、results.md のテスト項目が一致。test_interop_matrix.py 68 件成功)
    - ✅ 4.4. porter の分割 (S-01 から S-05) (11:28 確認: 委譲先が 11:28 に完了。5 ディレクトリで変更前とテスト ID、判定、results.md のテスト項目が一致)
    - ✅ 4.5. porter の再構成 (T-15 の `packetEmissionTest` の振り分けと `potrTcpControlTest` の新設、T-19 の `cmd/porter-testTest` の新設と `mock_porter` の期待値への書き換え) (12:07 T-15 と T-19 は最終仕様の停止条件に当たり、委譲先が未着手で停止。自走の指示により問い合わせず、残課題 BL-001 と BL-002 へ送った。元のディレクトリは変更前の構成のまま。第 3 ゲートで提示する) (06:26 第 3 ゲートでユーザーが承認。未確認の事項と未達の項目は、提示した扱い (残課題一覧) のまま受け入れ)
    - ✅ 4.6. cplat の改名 (R-05 から R-08、R-25 から R-27、R-44、R-45、R-52 から R-60。案件 261204-managed-system のコミットの後) (12:08 委譲 (kiro opus、4.6 から 4.8)) (12:42 porter、zlib、cjson、lua、sqlite、ルートの分をコミット (ルート 56a6d4be [skip ci])。cplat は委譲先が作業中) (14:11 委譲先が完了。18 ディレクトリで変更前とテスト ID、判定、results.md のテスト項目が一致 (Linux で 0 件の 3 ディレクトリを含む)。内容のある .warn なし)
    - ✅ 4.7. cplat の分割 (S-06 から S-19) (14:39 委譲先が完了。14 本を 32 本へ分割、共有のヘッダー 8 本を新設。Linux でビルドされる 11 ディレクトリで変更前と一致。Windows だけでビルドされる 3 ディレクトリ (accountLsaTest、serviceWindowsTest、etwSessionIntegrationTest) はスイートとテスト関数の組の照合だけで、4.16 で確認)
    - ✅ 4.8. cplat の再構成 (T-01 から T-08、T-11 から T-14、T-22 の `parseMockTest` の削除。`bench-ioTest/makepart.mk` のコメントの更新を含む) (15:07 委譲先が完了。T-03、T-04、T-07、T-13、T-14、T-22 は変更前と一致。T-01、T-02、T-05、T-06、T-08、T-11、T-12 は停止条件に当たり BL-005 へ。T-13 の 1 件の置き場所の判断を第 3 ゲートで提示) (06:26 第 3 ゲートでユーザーが承認。未確認の事項と未達の項目は、提示した扱い (残課題一覧) のまま受け入れ)
    - ✅ 4.9. ルートの app の改名と分割 (R-09 から R-19、R-29 から R-43、R-46、S-20。R-42 と R-43 は `integration/` への移動。`.vscode/c_cpp_properties.json` の同期と `verification-guide.md` の参照の更新を含む。案件 261205-test-tag-placement と 261205-process-orchestration-sample-backlog-phase3 より先) (12:08 委譲 (kiro opus、4.9 から 4.11)) (12:32 委譲先が完了。integration/ を override-sample と struct-meta に新設、ipcIntegrationTest を 3 本に分割。29 ディレクトリで変更前とテスト ID、判定、results.md が一致)
    - ✅ 4.10. zlib、cjson、lua、sqlite の改名 (R-28、R-47 から R-51 の `integration/` への移動と `integration/makefile` の新設、lua と sqlite の `cmd/` の削除、`README.md` の参照の更新) と cjson の再構成 (T-21 の `cmd/cjsonJsoncTest/` と `integration/cjsonIntegrationTest/` の新設)。案件 261205-test-tag-placement より先 (12:32 委譲先が完了。4 リポジトリに integration/makefile を新設、lua と sqlite の cmd/ を削除。8 ディレクトリで変更前と一致。cjson の docs/integer-extension-design.md の段階の表 (完了した作業の記録) の旧パスは、記録のため更新しない (統括の判断))
    - ✅ 4.11. ルートの app の再構成 (T-09、T-10、T-16 から T-18、T-20。`makepart.mk` のコメントの更新を含む) (12:35 T-09 と T-20 は変更前と一致。T-10、T-16、T-17、T-18 は停止条件に当たり、自走の指示により残課題 BL-003 へ送った) (06:26 第 3 ゲートでユーザーが承認。未確認の事項と未達の項目は、提示した扱い (残課題一覧) のまま受け入れ)
    - ✅ 4.12. 結合テストの子プロセスの診断の改善 (`app/porter/test/include/porter_child_process_test.h` の新設、`porterSendRecvTest.cc` の待機 23 か所の置き換えと `-l ERROR` の追加) (12:08 委譲 (kiro auto、4.12 と 4.13)) (12:11 委譲先が完了。porter_child_process_test.h を新設、待機 23 か所を置き換え、受信側の 22 起動に -l ERROR。make test 54 件合格、テスト ID は変更前と一致)
    - ✅ 4.13. `porter-bench` の p7 の失敗のメッセージの分離 (`app/porter/prod/src/cmd/porter-bench/porter-bench.cc`) (12:13 委譲先が完了。失敗の分類を 4 つに分け、未完了のクライアントごとの状態の行を追加。ビルドで警告なし、p7 の単独の成功)
    - ✅ 4.14. 正本ドキュメントおよびコード コメントへの永続的知見の反映 (16:52 how-to-test.md は 4.1 で反映済み (testfw 1ea1c1d)。porter_child_process_test.h の Doxygen (期限切れのときの診断の契約) と porter-bench.cc の失敗の段階の区別のコメントは 4.12、4.13 で反映済みを確認。performance-measurement.md は、特定した原因が連続した測定 (並びとポート) に依存しないため、反映計画の「連続した測定の注意点」が生じず、反映しない)
    - ✅ 4.15. Linux の局所ビルドと局所テスト、前後の比較 (AC-02 から AC-09、AC-13 から AC-16、AC-19、AC-20。再構成は元と移し先のディレクトリの全体で比較)、`.warn` の確認 (15:08 着手。CI (ルート 98512ca9) を起動し、Linux の全体は CI で確認。局所の前後比較は委譲先の照合の結果を確認) (16:52 委譲先の前後比較 (porter、cplat、ルートの app、zlib 等。ptd-baseline と ptd-snapshots) を確認済み。全体の Linux と Windows は CI 47761389751 (ルート 98512ca9) の結果待ち) (20:57 CI 47761389751 (ルート 98512ca9) が成功 (Linux の ol8、ol9、ol10 と Windows のビルドとテスト、bin-test、docs))
    - ✅ 4.16. Windows 側のセッションへの依頼 (Windows だけでビルドまたは試験される 6 つのテスト ディレクトリの確認 (AC-10)、変更前のディレクトリの生成物の削除) (15:08 c-mod-win に依頼 (ルート 98512ca9、cplat 61a49515)) (15:43 c-mod-win の報告: 6 ディレクトリとも make と make test が成功、失敗 0、内容のある .warn なし (29、22、9、4、14、11 件)。accountLsaTest の 22 件は、変更前のソースの TEST マクロ 20 本のうち 1 本が 3 値の TEST_P のため 22 件で、変更前と一致。古いディレクトリの生成物 65 ディレクトリを Windows で削除)
    - ✅ 4.17. p7 の反復の実行 (Linux と、Windows 側のセッションへの依頼。AC-16、AC-17) と、結果に応じた確認項目の追加または残課題一覧への記録 (AC-18) (12:13 Windows の反復を c-mod-win に依頼 (porter 2644543)。Linux の反復は、WSL のビルドとテストが落ち着いた後に統括が実施) (14:24 Windows の反復を完了 (p7 の起動ごとの失敗率 15% から 20%、すべて register_incomplete)。結果は「反映と検証の記録」。Linux の反復と原因の調査が残る) (14:28 読み取りだけの原因の調査で、登録の DATA がサーバー側の接続の確立より先に届き破棄される競合が最有力 (BL-004)。Linux の反復と、確定の検証 (接続済みピア数の診断、一時的な待機での再現) は ptd2 の後) (15:08 Linux (WSL) の反復を開始 (porter 2644543 以降の main、scratchpad/p7loop。約 1.5 時間、その間 WSL でほかのビルドとテストをしない)) (16:45 Linux の反復を完了 (p7 の起動ごとの失敗 18%、すべて register_incomplete)。一時的な診断のビルドで原因の確定を実施中 (porter-bench.cc の一時的な変更は確定後に戻す)) (16:51 Linux の反復と原因の確定を完了 (失敗時はサーバーの接続済みピア数 4、登録の DATA の破棄のトレースあり)。最終仕様に従い、修正の内容を確認項目 (BL-004) として第 3 ゲートで提示する) (06:26 第 3 ゲートでユーザーが承認。未確認の事項と未達の項目は、提示した扱い (残課題一覧) のまま受け入れ)
    - ✅ 4.18. CI の確認 (AC-11、AC-12。警告のまとめと注釈を含む) (20:57 CI 47761389751 は全ジョブ成功。警告のアーティファクト (*-warns) はなく、warnings-summary は「No warning artifacts were uploaded in this run.」、注釈 0 件)
    - ✅ 4.19. 受入条件への適合確認 (21:19 委譲先の確認 (scratchpad/deleg/ptd5-result.md) を確認。AC-01、03 から 05、07、08、10 から 18 は各作業と CI で確認済み。AC-09、AC-20 は合格。AC-02 は、停止条件で見送った再構成 (BL-001、002、003、005) の不適合のほかに、(a) 案件 process-orchestration-sample-backlog-phase3 の作業 4.7 で加わった ipcTransportUnixLinuxTest.cc の 3 スイート (同案件で分割中)、(b) testfw の 4 ディレクトリ (BL-006) が残る。AC-06 は、完了した移行作業の記録 (string-catalog-filter-migration-design.md の段階の表。cjson と同じく更新しない) と、実在しない app/example の例示だけで、旧い名前への参照は 0 件 (統括の判断)。AC-19 は clang-format が合格。text_style_jp の指摘は、確認のタグの置き場所の移行で取りこぼしたヘッダー 4 本 (案件 test-tag-placement の手直しとして修正中) と、改名の前からある行 (BL-007)。AC-02 と AC-19 は第 3 ゲートで提示する) (06:26 第 3 ゲートでユーザーが承認。未確認の事項と未達の項目は、提示した扱い (残課題一覧) のまま受け入れ)
    - ✅ 4.20. 簡易 ADR の最終確認 (21:20 LADR-001 から 018 の決定と実施を照合。再構成の 13 件を停止条件で見送ったことを LADR-009 の経緯に記録。LADR-005 の修正は Q-041 の回答待ち (回答後に決定を補足))
    - ✅ 4.21. 残課題一覧の再構築と整理、対策元の 3 項目の最終状態の確定 (21:20 残課題一覧を整理済みにした (BL-001 から BL-007。すべて今回は対策しなかった残渣)。対策元の BL-002 (consumable phase2) と BL-023 (general の inventory) を対応済みに、BL-012 (porter の inventory) は Q-041 の回答待ちのため対応中のまま経緯を追記。Q-041 の回答後に BL-004 と BL-012 の最終状態を確定する) (05:45 Q-041 の回答 (C) により、BL-004 をライブラリの修正の課題として書き直し、優先度を高 (次の案件で最優先) にした。この案件では p7 を変更しない)
- ✅ 5. 成果物の承認の受付 (第 3 ゲート)
    - ✅ 5.1. 成果物・検証結果・残課題の提示 (全案件の完了時に一覧で提示する (一括進行の第 3 ゲート)。Q-041 の回答もあわせて受ける) (06:26 一括提示を実施)
    - ✅ 5.2. 対話セッションにおける成果物の承認の受付 (06:26 ユーザーが対話で「承認」と回答)

## 対象と参照資料

対象成果物: `framework/testfw/docs/how-to-test.md`、porter のテスト (`app/porter/test/src/`、`app/porter/test/include/`) と `auth_test/data` の参照元 (`bin/interop_matrix.py`、`bin_test/test_interop_matrix.py`、`docs/interop-test.md`)、`app/porter/prod/src/cmd/porter-bench/porter-bench.cc`、cplat のテスト (`app/cplat/test/src/` の改名 7 ディレクトリ、分割 14 本、再構成 T-01 から T-08 と T-11 から T-14)、zlib と cjson のテスト、ルートの app のテスト (override-sample、calc、service-sample、string-catalog-sample、struct-meta、process-orchestration-sample、tutorial、subfolder-sample)、`app/tutorial/README.md`、`.vscode/c_cpp_properties.json`。lua と sqlite のテストも加わります (Q-034 の回答)。openssl は変えません。一覧は最終仕様の「書き込み先のファイル」にあります。

今回の対象範囲: 次の 3 項目です。

- `app/general/docs/prompts/current/261130-consumable-backlog-items-phase2-backlog.md` の BL-002 (テストのファイル名とスイート名の命名)
- `app/general/docs/prompts/current/261203-past-backlog-inventory-backlog.md` の BL-023 (結合テストで待ち受けの失敗の理由が出ない)
- `app/porter/docs/prompts/current/261203-past-backlog-inventory-backlog.md` の BL-012 (`porter-bench` の p7 の接続・登録の失敗)

同じ棚卸しの BL-020 (`porter-test` の一時ファイルのパスの固定長の配列) は、cplat の一時ファイルの API と Windows の長いパスの扱いに連動するため、この案件の対象外です。

書き込み可能な検討文書: この文書、検討用 Markdown (`261205-porter-test-diagnostics-discussion.md`)、簡易 ADR (`261205-porter-test-diagnostics-lightadr.md`)

参照資料と版: 検討の開始時はルート 6284ce14、porter 93bb7ca、testfw 7d70776。最終仕様の事実は、ルート 71e500cb、porter 0ac3525、cplat 309b218b、testfw ccd54c1 (2026-12-05 の作業ツリー) で確かめました。ディレクトリ名と対象ソースの対応の走査は、ルート 176bec13、porter 8f2cfde、cplat 79ea83bb (2026-12-06 の作業ツリー) で行いました。規範は `framework/testfw/docs/how-to-test.md` の「ディレクトリ名を対象ソースに一致させる」と「テスト ファイルとスイート名を一致させる」です。

着手の時期: この文書は、次のイテレーションに向けて先行して作成しました。実装の着手は、いまのイテレーション (案件 261205-makefw-windows-long-path と 261205-blank-line-migration) の完了後です。

自走の前提: 特別な実機、管理者権限、別のユーザー、外部への送信は要りません。Linux (WSL) の局所ビルドと局所テストで、命名の変更、結合テストの診断、p7 の診断の分離を確かめられます。Windows の確認は、CI か、Windows 側のセッションへの依頼で行います。p7 の失敗の過去の記録は Windows が 3 回、Linux が 1 回のため、原因の調査を Windows でも行うかを [Q-006](261205-porter-test-diagnostics-discussion.md#q-006-p7-の原因調査の実行環境) で確認します。

並行する案件との書き込み先の関係: 最終仕様の「並行する案件との関係とコミットの順序」にまとめました。要点は次のとおりです。

- cplat は、案件 261204-managed-system を先にし、この案件の改名と分割の後に、案件 261205-test-tag-placement のタグの移動を適用します。案件 261205-service-dispatcher-testfw-mock とは、ファイルが重なりません。
- ルートの app は、この案件を先にし、案件 261205-test-tag-placement、案件 261205-process-orchestration-sample-backlog-phase3 (`ipcUnitTest` の修正と移設) の順です。
- zlib、cjson、lua、sqlite は、案件 261205-test-tag-placement もテスト ファイルを変えます。[Q-033](261205-porter-test-diagnostics-discussion.md#q-033-追加のサブモジュールとタグの移動の案件の順序) の回答で、この案件を先にします。
- testfw は、`docs/how-to-test.md` だけを変えます。案件 261205-test-hang-and-bin-test-skip とは節が別で、この案件を先にします。testfw のプロセス制御は変えません。

## 観点別の確認

| 観点 | 状態 | 根拠・関連 Q |
| --- | --- | --- |
| 目的・利用者 | 確認済み | テストを書く開発者とエージェントが名前の規則を推測でき、結合テストと性能測定の失敗の原因を出力から特定できるようにします (対策元の 3 項目の記載) |
| 範囲・境界 | 確認済み | 命名の範囲は [Q-001](261205-porter-test-diagnostics-discussion.md#q-001-命名を直す範囲)、[Q-007](261205-porter-test-diagnostics-discussion.md#q-007-ハイフンを含むコマンドのテストの名前)、[Q-008](261205-porter-test-diagnostics-discussion.md#q-008-先頭が大文字のスイート名)、[Q-009](261205-porter-test-diagnostics-discussion.md#q-009-複数のスイートを持つファイルの分割)、[Q-010](261205-porter-test-diagnostics-discussion.md#q-010-例示用のテストの名前)、診断の範囲は [Q-003](261205-porter-test-diagnostics-discussion.md#q-003-待ち受けの失敗の診断の範囲) と [Q-004](261205-porter-test-diagnostics-discussion.md#q-004-子プロセスの出力を示す処理の置き場所)、p7 の範囲は [Q-005](261205-porter-test-diagnostics-discussion.md#q-005-p7-の失敗への対処の範囲) の回答で確定しました。局所対応と横断的対応の境界は [Q-004](261205-porter-test-diagnostics-discussion.md#q-004-子プロセスの出力を示す処理の置き場所) (porter の中に置く) です。`override-sample` のコマンドのテストの形は [Q-021](261205-porter-test-diagnostics-discussion.md#q-021-override-sample-のテストを規則に合わせる形)、ディレクトリ名と対象ソースの対応の不適合を直す範囲は [Q-022](261205-porter-test-diagnostics-discussion.md#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) の回答で確定しました。規則から形が決まらない不適合の種類ごとの形は [Q-024](261205-porter-test-diagnostics-discussion.md#q-024-複数のファイルを持つディレクトリの改名でのファイル名) から [Q-030](261205-porter-test-diagnostics-discussion.md#q-030-大文字の続くソース名の-lowercamelcase-化)、`TEST_SRCS` を持たないテストを範囲に含めるかは [Q-031](261205-porter-test-diagnostics-discussion.md#q-031-test_srcs-を持たない-integration-の外のテスト) の回答で確定しました (LADR-010 から LADR-017)。`TEST_SRCS` を持たないテストの残りは [Q-034](261205-porter-test-diagnostics-discussion.md#q-034-test_srcs-を持たないテストの残りの扱い)、改名しないディレクトリのファイル名の接頭辞は [Q-037](261205-porter-test-diagnostics-discussion.md#q-037-ファイル名の接頭辞の規則の規範への明記)、名前に OS の接尾辞を含む既存のディレクトリは [Q-039](261205-porter-test-diagnostics-discussion.md#q-039-os-の接尾辞を含む名前の既存のディレクトリの扱い) の回答で確定しました (LADR-010、LADR-011、LADR-017) |
| 入力・根拠 | 確認済み | 2026-12-05 の作業ツリー (ルート 71e500cb) で、対象のコード、規範、全件の走査の結果を確認しました (簡易 ADR の各決定の「得られた事実」) |
| 整合性・依存関係 | 確認済み | 規則の明記は [Q-002](261205-porter-test-diagnostics-discussion.md#q-002-命名の規則の明記)、ハイフンを含むソースのテストとの整合は [Q-007](261205-porter-test-diagnostics-discussion.md#q-007-ハイフンを含むコマンドのテストの名前)、`how-to-test.md` が例に挙げる `static-access/` との整合は [Q-010](261205-porter-test-diagnostics-discussion.md#q-010-例示用のテストの名前) の回答で確定しました。`static-access/` の新しい名前は [Q-023](261205-porter-test-diagnostics-discussion.md#q-023-staticaccesstest-の規則との違いの書き方) の回答で規則どおりの `samplestaticTest` に確定し、例外はなくなりました。並行する案件とのコミットの順序は、最終仕様に記載しました。再構成のコミットの分け方は [Q-032](261205-porter-test-diagnostics-discussion.md#q-032-再構成のコミットの分け方)、追加のサブモジュールと案件 261205-test-tag-placement の順序は [Q-033](261205-porter-test-diagnostics-discussion.md#q-033-追加のサブモジュールとタグの移動の案件の順序) の回答で確定しました (LADR-008、LADR-018)。`integration/` へ移すテストの名前は [Q-035](261205-porter-test-diagnostics-discussion.md#q-035-integration-へ移すテストの名前)、cjson の `cjsonTest.cc` の扱いは [Q-036](261205-porter-test-diagnostics-discussion.md#q-036-cjson-の-cjsontestcc-の扱い)、移し先のファイルと名前が重なる場合のファイル名は [Q-038](261205-porter-test-diagnostics-discussion.md#q-038-移し先のファイルと名前が重なる場合のファイル名) の回答で確定しました (LADR-010、LADR-016、LADR-017)。語幹を付けた名前で同じ語が重なる場合のファイル名は [Q-040](261205-porter-test-diagnostics-discussion.md#q-040-語幹を付けた名前で同じ語が重なる場合のファイル名) で確認中です |
| 実現性・例外 | 確認済み | [Q-005](261205-porter-test-diagnostics-discussion.md#q-005-p7-の失敗への対処の範囲) と [Q-006](261205-porter-test-diagnostics-discussion.md#q-006-p7-の原因調査の実行環境) の回答 (Linux と Windows で反復し、再現しない場合は診断を追加済みで再発待ちとして残課題一覧に記録)。分割したファイルの間でのサブ手順の参照は、`framework/testfw/docs/test-subprocedures.md` で可能と確認しました |
| 受入条件・検証 | 確認済み | 最終仕様の AC-01 から AC-20。p7 の完了の基準は [Q-005](261205-porter-test-diagnostics-discussion.md#q-005-p7-の失敗への対処の範囲) の回答、反復の回数は [Q-014](261205-porter-test-diagnostics-discussion.md#q-014-p7-の反復の回数) の回答、例示用のテストの新しい名前は [Q-011](261205-porter-test-diagnostics-discussion.md#q-011-param-test-の新しい名前) から [Q-013](261205-porter-test-diagnostics-discussion.md#q-013-subfolder-sample-のテストの新しい名前) の回答で確定しました。AC-02 の走査の判定の範囲は [Q-022](261205-porter-test-diagnostics-discussion.md#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) の回答で確定しました。規範に加える規則による判定は [Q-025](261205-porter-test-diagnostics-discussion.md#q-025-os-ごとに分けたソースのテストの名前と形)、[Q-027](261205-porter-test-diagnostics-discussion.md#q-027-主たる対象が名前から決まらないディレクトリの扱い)、[Q-028](261205-porter-test-diagnostics-discussion.md#q-028-カバレッジ以外の目的で-test_srcs-を使うテスト)、[Q-029](261205-porter-test-diagnostics-discussion.md#q-029-同じソースを対象にしリンクの構成が異なるディレクトリ) の回答で確定しました。`TEST_SRCS` を持たないテストの残りの判定は [Q-034](261205-porter-test-diagnostics-discussion.md#q-034-test_srcs-を持たないテストの残りの扱い)、ファイル名の接頭辞の判定の範囲は [Q-037](261205-porter-test-diagnostics-discussion.md#q-037-ファイル名の接頭辞の規則の規範への明記)、名前に OS の接尾辞を含むディレクトリの判定と AC-10 の対象は [Q-039](261205-porter-test-diagnostics-discussion.md#q-039-os-の接尾辞を含む名前の既存のディレクトリの扱い) の回答で確定しました |

## 質問一覧

各 Q の本文は検討用 Markdown にあります。

| Q-ID | 論点 | 状態 | 依存・関連 | 反映先の決定 |
| --- | --- | --- | --- | --- |
| [Q-001](261205-porter-test-diagnostics-discussion.md#q-001-命名を直す範囲) | 命名を直す範囲 | 解決済み | Q-002、Q-007、Q-008、Q-009、Q-010 | LADR-001 |
| [Q-002](261205-porter-test-diagnostics-discussion.md#q-002-命名の規則の明記) | 命名の規則の明記 | 解決済み | Q-001、Q-007、Q-010 | LADR-002 |
| [Q-003](261205-porter-test-diagnostics-discussion.md#q-003-待ち受けの失敗の診断の範囲) | 待ち受けの失敗の診断の範囲 | 解決済み | Q-004 | LADR-003 |
| [Q-004](261205-porter-test-diagnostics-discussion.md#q-004-子プロセスの出力を示す処理の置き場所) | 子プロセスの出力を示す処理の置き場所 | 解決済み | Q-003 | LADR-004 |
| [Q-005](261205-porter-test-diagnostics-discussion.md#q-005-p7-の失敗への対処の範囲) | p7 の失敗への対処の範囲 | 解決済み | Q-006 | LADR-005 |
| [Q-006](261205-porter-test-diagnostics-discussion.md#q-006-p7-の原因調査の実行環境) | p7 の原因調査の実行環境 | 解決済み | Q-005 | LADR-006 |
| [Q-007](261205-porter-test-diagnostics-discussion.md#q-007-ハイフンを含むコマンドのテストの名前) | ハイフンを含むコマンドのテストの名前 | 解決済み | Q-001、Q-002 | LADR-002 |
| [Q-008](261205-porter-test-diagnostics-discussion.md#q-008-先頭が大文字のスイート名) | 先頭が大文字のスイート名 | 解決済み | Q-001、Q-002 | LADR-001 |
| [Q-009](261205-porter-test-diagnostics-discussion.md#q-009-複数のスイートを持つファイルの分割) | 複数のスイートを持つファイルの分割 | 解決済み | Q-001 | LADR-007 |
| [Q-010](261205-porter-test-diagnostics-discussion.md#q-010-例示用のテストの名前) | 例示用のテストの名前 | 解決済み | Q-001、Q-002、Q-007、Q-011、Q-012、Q-013 | LADR-001、LADR-002 |
| [Q-011](261205-porter-test-diagnostics-discussion.md#q-011-param-test-の新しい名前) | param-test の新しい名前 | 解決済み | Q-010 | LADR-001 |
| [Q-012](261205-porter-test-diagnostics-discussion.md#q-012-static-access-の新しい名前) | static-access の新しい名前 | 解決済み | Q-010 | LADR-001、LADR-002 |
| [Q-013](261205-porter-test-diagnostics-discussion.md#q-013-subfolder-sample-のテストの新しい名前) | subfolder-sample のテストの新しい名前 | 解決済み | Q-007、Q-010 | LADR-001 |
| [Q-014](261205-porter-test-diagnostics-discussion.md#q-014-p7-の反復の回数) | p7 の反復の回数 | 解決済み | Q-005、Q-006、Q-015 | LADR-005 |
| [Q-015](261205-porter-test-diagnostics-discussion.md#q-015-p7-の反復で使うオプション) | p7 の反復で使うオプション | 解決済み | Q-005、Q-014 | LADR-005 |
| [Q-016](261205-porter-test-diagnostics-discussion.md#q-016--l-error-を加える起動の範囲) | -l ERROR を加える起動の範囲 | 解決済み | Q-003、Q-004 | LADR-003 |
| [Q-017](261205-porter-test-diagnostics-discussion.md#q-017-分割で設ける共有のヘッダーの名前) | 分割で設ける共有のヘッダーの名前 | 解決済み | Q-009 | LADR-007 |
| [Q-018](261205-porter-test-diagnostics-discussion.md#q-018-auth_test-の分割後のスイート名) | auth_test の分割後のスイート名 | 解決済み | Q-001、Q-009 | LADR-007 |
| [Q-019](261205-porter-test-diagnostics-discussion.md#q-019-改名と分割のコミットの分け方) | 改名と分割のコミットの分け方 | 解決済み | Q-001、Q-009 | LADR-008 |
| [Q-020](261205-porter-test-diagnostics-discussion.md#q-020-override-sampleiotest-の名前の扱い) | override-sampleIoTest の名前の扱い | 解決済み | Q-007、Q-021 | LADR-001 |
| [Q-021](261205-porter-test-diagnostics-discussion.md#q-021-override-sample-のテストを規則に合わせる形) | override-sample のテストを規則に合わせる形 | 解決済み | Q-007、Q-020、Q-022 | LADR-001 |
| [Q-022](261205-porter-test-diagnostics-discussion.md#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) | ディレクトリ名と対象ソースの対応の不適合の扱い | 解決済み | Q-001、Q-020、Q-021、Q-024 から Q-033 | LADR-009 |
| [Q-023](261205-porter-test-diagnostics-discussion.md#q-023-staticaccesstest-の規則との違いの書き方) | staticAccessTest の規則との違いの書き方 | 解決済み | Q-010、Q-012 | LADR-001、LADR-002 |
| [Q-024](261205-porter-test-diagnostics-discussion.md#q-024-複数のファイルを持つディレクトリの改名でのファイル名) | 複数のファイルを持つディレクトリの改名でのファイル名 | 解決済み | Q-022、Q-030 | LADR-010 |
| [Q-025](261205-porter-test-diagnostics-discussion.md#q-025-os-ごとに分けたソースのテストの名前と形) | OS ごとに分けたソースのテストの名前と形 | 解決済み | Q-022、Q-026、Q-028 | LADR-011 |
| [Q-026](261205-porter-test-diagnostics-discussion.md#q-026-主たる対象が名前から決まるディレクトリの残りのソース) | 主たる対象が名前から決まるディレクトリの残りのソース | 解決済み | Q-022、Q-024、Q-025 | LADR-012 |
| [Q-027](261205-porter-test-diagnostics-discussion.md#q-027-主たる対象が名前から決まらないディレクトリの扱い) | 主たる対象が名前から決まらないディレクトリの扱い | 解決済み | Q-022、Q-024、Q-026 | LADR-013 |
| [Q-028](261205-porter-test-diagnostics-discussion.md#q-028-カバレッジ以外の目的で-test_srcs-を使うテスト) | カバレッジ以外の目的で TEST_SRCS を使うテスト | 解決済み | Q-022、Q-025 | LADR-014 |
| [Q-029](261205-porter-test-diagnostics-discussion.md#q-029-同じソースを対象にしリンクの構成が異なるディレクトリ) | 同じソースを対象にしリンクの構成が異なるディレクトリ | 解決済み | Q-022、Q-024 | LADR-015 |
| [Q-030](261205-porter-test-diagnostics-discussion.md#q-030-大文字の続くソース名の-lowercamelcase-化) | 大文字の続くソース名の lowerCamelCase 化 | 解決済み | Q-022、Q-024 | LADR-016 |
| [Q-031](261205-porter-test-diagnostics-discussion.md#q-031-test_srcs-を持たない-integration-の外のテスト) | TEST_SRCS を持たない integration の外のテスト | 解決済み | Q-021、Q-022 | LADR-017 |
| [Q-032](261205-porter-test-diagnostics-discussion.md#q-032-再構成のコミットの分け方) | 再構成のコミットの分け方 | 解決済み | Q-019、Q-022 | LADR-008 |
| [Q-033](261205-porter-test-diagnostics-discussion.md#q-033-追加のサブモジュールとタグの移動の案件の順序) | 追加のサブモジュールとタグの移動の案件の順序 | 解決済み | Q-022、Q-028 | LADR-018 |
| [Q-034](261205-porter-test-diagnostics-discussion.md#q-034-test_srcs-を持たないテストの残りの扱い) | TEST_SRCS を持たないテストの残りの扱い | 解決済み | Q-028、Q-031、Q-035 | LADR-017 |
| [Q-035](261205-porter-test-diagnostics-discussion.md#q-035-integration-へ移すテストの名前) | integration へ移すテストの名前 | 解決済み | Q-031、Q-034 | LADR-017 |
| [Q-036](261205-porter-test-diagnostics-discussion.md#q-036-cjson-の-cjsontestcc-の扱い) | cjson の cjsonTest.cc の扱い | 解決済み | Q-024、Q-027 | LADR-016 |
| [Q-037](261205-porter-test-diagnostics-discussion.md#q-037-ファイル名の接頭辞の規則の規範への明記) | ファイル名の接頭辞の規則の規範への明記 | 解決済み | Q-024 | LADR-010 |
| [Q-038](261205-porter-test-diagnostics-discussion.md#q-038-移し先のファイルと名前が重なる場合のファイル名) | 移し先のファイルと名前が重なる場合のファイル名 | 解決済み | Q-024、Q-026、Q-029 | LADR-010 |
| [Q-039](261205-porter-test-diagnostics-discussion.md#q-039-os-の接尾辞を含む名前の既存のディレクトリの扱い) | OS の接尾辞を含む名前の既存のディレクトリの扱い | 解決済み | Q-025、Q-026 | LADR-011 |
| [Q-040](261205-porter-test-diagnostics-discussion.md#q-040-語幹を付けた名前で同じ語が重なる場合のファイル名) | 語幹を付けた名前で同じ語が重なる場合のファイル名 | 解決済み | Q-024、Q-037、Q-038 | LADR-010 |
| [Q-041](261205-porter-test-diagnostics-discussion.md#q-041-p7-の登録の破棄への対処の範囲) | p7 の登録の破棄への対処の範囲 | 解決済み | Q-005 | LADR-005、BL-004 |

## 対象成果物と合意版

最終決定事項 (最終仕様) の設計書: `261205-porter-test-diagnostics-design.md`

検討用 Markdown の合意版 (第 1 ゲート): 版 2 (2026-12-05 16:45 に残懸念なしを確認)

最終仕様 (design.md) の合意版 (第 2 ゲート): 未承認 (2026-12-06 15:40 に Q-034 から Q-039 の回答を反映した案。2026-12-06 14:43 に Q-040 の回答を反映した案)

更新予定の成果物: testfw の `docs/how-to-test.md`、porter のテストと `porter-bench.cc` と `auth_test/data` の参照元、cplat のテスト (改名 9 ディレクトリと 9 ディレクトリのファイル名、分割 14 本、再構成 T-01 から T-08、T-11 から T-14、T-22)、zlib、cjson、lua、sqlite のテストと `README.md`、ルートの app のテスト (8 つの app)、`app/tutorial/README.md`、`.vscode/c_cpp_properties.json`。規則から名前が決まる改名は 35 ディレクトリ (R-01 から R-61。このほか R-19 の 2 ディレクトリ、`integration/` へ移す 7 ディレクトリ、R-44 から R-46 の 3 ディレクトリ、改名しない 10 ディレクトリのファイル名)、分割は 20 本を 50 本へ、再構成は T-01 から T-21 (38 ディレクトリのうち 23 を変更し、新設 34、廃止 12)。一覧は最終仕様の「書き込み先のファイル」

受入条件: 最終仕様の AC-01 から AC-20。要約は、(1) 全件の走査で規則に合わない名前、複数のスイートを持つファイル、ディレクトリ名と対象ソースの不対応、`TEST_SRCS` が 2 本以上のディレクトリ、同じソースを対象にする複数のディレクトリ、ディレクトリ名の語幹で始まらないファイルが 0 件 と、`TEST_SRCS` を持たず `integration/` の外にあるディレクトリが 0 件 (規範に明記する規則と例外で判定)、(2) 改名、分割、再構成の前後で、テストの一覧、件数、`results.md` のテスト項目が一致、(3) 待ち受けの失敗時に子プロセスの出力が失敗のメッセージに出る、(4) p7 の失敗のメッセージが 4 種類に分かれ、Linux と Windows の反復の結果が記録されている、(5) Linux の局所テスト、Windows 側のセッションでの Windows だけでビルドまたは試験される 6 ディレクトリの確認、CI がすべて成功

## 経緯

| 日時 (JST) | 出来事 | 内容・参照先 |
| --- | --- | --- |
| 2026-12-05 08:30 | 案件の開始 | 次のイテレーションに向けて、統括の指示で全体管理文書と検討用 Markdown を先行して作成。実装の着手は、いまのイテレーションの完了後 |
| 2026-12-05 09:13 | ユーザーの回答の記録 | Q-001 は C (推奨は A。cplat とルートの app の不適合も直す)、Q-006 は B (推奨は A。Windows 側のセッションにも反復を依頼)、ほかは推奨案。cplat は案件 261204-managed-system のコミットの後、ルートの app は案件 261205-test-tag-placement とコミットの順序を調整する。全 Q を解決済みとして記録 |
| 2026-12-05 12:40 | 簡易 ADR の作成と、対策元の残課題一覧への合意方針の反映 | `261205-porter-test-diagnostics-lightadr.md` を作成 (LADR-001 から LADR-006)。対策元の 3 項目の「継続作業での経緯と対処」に合意した方針を追記 (状態は「検討中」のまま) |
| 2026-12-05 12:45 | 作業の中断 (WBS 1.4 をブロック中に変更) | 最終仕様に載せる不適合の全件を走査した結果、質問の時点で件数を示していない 3 種類の形が見つかった。直す範囲の判断が回答の範囲を超えるため、第 1 ゲートへ進まず、最終仕様を作成していない。追加の Q の文案を統括へ報告。走査の結果は簡易 ADR の LADR-001 の「得られた事実」 |
| 2026-12-05 16:02 | 追加の Q | 最終仕様の作成の前の全件の走査で、Q-001 の時点で件数を示していなかった命名の形 (ハイフンを含むコマンドのテスト 19 ディレクトリ、先頭が大文字のスイート名 4 本、複数のスイートを持つファイル 18 本、例示用のテスト 7 本) が見つかったため、Q-007 から Q-010 を追加し、検討用 Markdown を版 2 にした。前回の報告の cplat のコマンドのテストは 12 ディレクトリ (13 ではない) |
| 2026-12-05 16:33 | 追加の Q の回答の記録 | Q-007 B (補足あり)、Q-008 A、Q-009 A、Q-010 A。範囲が推奨より広がったため、最終仕様の案でコミットの順序と Windows での確認を示す |
| 2026-12-05 16:45 | 簡易 ADR への反映と第 1 ゲートの通過 | Q-007 から Q-010 の回答を LADR-001 と LADR-002 に反映し、LADR-007 を追加。全 10 問が解決済みで、未解決の懸念がないことを確認。検討用 Markdown の合意版は版 2 |
| 2026-12-05 17:05 | 最終仕様の案の作成と WBS の見直し | `261205-porter-test-diagnostics-design.md` を作成 (改名 R-01 から R-18、分割 S-01 から S-20、受入条件 AC-01 から AC-20)。WBS の項目 4 を最終仕様に合わせて 17 項目に見直し。対策元の 3 項目を「対応中」に更新。第 2 ゲートの承認待ち |
| 2026-12-05 23:40 | 最終仕様の案の監査と追加の Q | 最終仕様の案に、回答で決まっていない自明でない判断が 10 件残っていたため、Q-011 から Q-020 を追加し、検討用 Markdown を版 3 にした。最終仕様の該当箇所は「未決定」の注記に置き換えた。状態を「検討中」に戻し、回答を最終仕様に反映してから承認を依頼する |
| 2026-12-06 11:31 | 追加の Q の回答の記録 | 追加の Q 10 件の回答を記録した。簡易 ADR と最終仕様へ反映する |
| 2026-12-06 11:55 | 回答の反映と追加の Q | Q-011 から Q-020 の回答を簡易 ADR (LADR-001、LADR-002、LADR-003、LADR-005、LADR-007 に追記し、LADR-008 を新設) と最終仕様に反映した。Q-020 C の具体的な形を決める Q-021、反映の後の点検で見つかった自明でない判断 (ディレクトリ名と対象ソースの対応の不適合 35 ディレクトリなどの扱いを Q-022、`staticAccessTest` の例外の書き方を Q-023) を追加し、検討用 Markdown を版 4 にした。最終仕様の該当箇所は「未決定」の注記を残した |
| 2026-12-06 13:08 | 追加の Q の回答の記録 | 追加の Q 3 件の回答を記録した。簡易 ADR と最終仕様へ反映する |
| 2026-12-06 13:40 | 回答の反映と追加の Q | Q-021 (B)、Q-022 (C)、Q-023 (D) の回答を簡易 ADR (LADR-001、LADR-002 を更新し、LADR-009 を新設) と最終仕様に反映した。Q-023 の回答で、Q-012 の回答による `staticAccessTest` を規則どおりの `samplestaticTest` に置き換えた。Q-022 C で範囲が広がり、規則から名前が一意に決まる 25 ディレクトリの改名 (R-20 から R-41、R-12 から R-14 の変更) を最終仕様に加え、形が決まらない 38 ディレクトリの種類ごとの扱いと、範囲、コミットの分け方、順序を Q-024 から Q-033 として追加し、検討用 Markdown を版 5 にした。WBS の項目 4 を 19 項目に見直した |
| 2026-12-06 13:51 | 追加の Q の回答の記録 | 追加の Q 10 件の回答を記録した。簡易 ADR と最終仕様へ反映する |
| 2026-12-06 14:55 | 回答の反映と追加の Q | Q-024 から Q-033 の回答を簡易 ADR (LADR-008、LADR-009 を更新し、LADR-010 から LADR-018 を新設) と最終仕様 (改名 R-42、R-43 の追加、R-27 のファイル名、再構成 T-01 から T-21 の新設、コミットの 3 分割、書き込み先、順序、受入条件) に反映した。反映の後の点検で見つかった自明でない判断を Q-034 から Q-039 として追加し、検討用 Markdown を版 6 にした。最終仕様の該当箇所は「未決定」の注記に置き換えた |
| 2026-12-06 14:23 | 追加の Q の回答の記録 | 追加の Q 6 件の回答を記録した (すべて推奨)。簡易 ADR と最終仕様へ反映する |
| 2026-12-06 15:45 | 回答の反映と追加の Q | Q-034 から Q-039 の回答を簡易 ADR (LADR-010、LADR-011、LADR-016、LADR-017、LADR-018 を更新) と最終仕様 (改名 R-44 から R-61 の追加と R-01、R-15、R-42、R-43 の名前の確定、T-21 の `cjsonTest.cc` の移動、T-22 の削除、移したテストのファイル名、規範に加える規則と例外、書き込み先への lua と sqlite の追加、受入条件) に反映した。反映の後の点検で、語幹を付けた名前で同じ語が重なる 2 本の扱いが規則から決まらないため Q-040 を追加し、検討用 Markdown を版 7 にした。WBS の項目 4 を 21 項目に見直した |
| 2026-12-06 14:43 | 追加の Q の回答の記録と反映 | Q-040 B を記録し、LADR-010 と最終仕様 (命名の規則、R-55、S-18) へ反映した。自明でない判断は残っていない。最終仕様の承認待ち |
| 2026-12-07 08:25 | 最終仕様の承認 (第 2 ゲート) | ユーザーが対話で、承認待ちの案件をすべて承認した (「承認待ちの案件をすべて承認します。Windows, wsl で分担して順次進めてください」)。統括 (WSL 側の c-mod-wsl) が作業順を立て、委譲先と Windows 側のセッション (c-mod-win) と連携して進める |
| 2026-12-07 20:58 | 確認項目の追加 (p7) | 最終仕様 (p7 の原因を特定できた場合は修正の内容を確認項目として追加) に従い、[Q-041](261205-porter-test-diagnostics-discussion.md#q-041-p7-の登録の破棄への対処の範囲) を追加。検討用 Markdown の版を 8 に更新。回答は第 3 ゲートの提示とあわせて受ける |
| 2026-12-08 05:50 | 回答の反映 (Q-041) | [Q-041](261205-porter-test-diagnostics-discussion.md#q-041-p7-の登録の破棄への対処の範囲) の回答 (C: ライブラリを直す。別の案件) を、LADR-005 の決定の補足と残課題一覧の BL-004 (優先度を高、次の案件で最優先) に反映。検討用 Markdown の版を 9 に更新 |
| 2026-12-09 06:26 | 第 3 ゲートの通過 | 全案件の一括提示に対し、ユーザーが対話で「承認」と回答した。未確認の事項と未達の項目は、提示した扱い (残課題一覧) のまま受け入れた |

## 反映と検証の記録

作業後の対応箇所、検証結果、未完了項目を記録します。

### p7 の反復 (Windows)

2026-12-07 に、Windows 側のセッションが 250 回の反復を行いました (Windows 11、MSVC、porter 2644543、`--cond` と `--port` だけを指定、反復中はほかのビルドとテストを実行しない、所要時間は約 2 時間 6 分)。

| 並び | 失敗した回 / 50 回 | p7 の起動ごとの失敗 |
| --- | --- | --- |
| 単独 | 8 (16%) | 8 / 50 |
| p6 から p7 (同じポート) | 8 (16%) | 8 / 50 (p6 は 0 / 50) |
| p6 から p7 (別のポート) | 10 (20%) | 10 / 50 (p6 は 0 / 50) |
| p7 から p7 (同じポート) | 14 (28%) | 15 / 100 |
| p7 から p7 (別のポート) | 16 (32%) | 17 / 100 |

- p7 の起動ごとの失敗率は、どの並びでも 15% から 20% で、直前の起動やポートの違いによる差は見られません。p6 は 100 回すべて成功しました。
- 失敗の表示は、すべて `[P7] stage=register_incomplete` でした (`pending=1/4` が 57 件、`pending=2/4` が 1 件)。`register_send`、`register_send_timeout`、`connect_incomplete` は 0 件です。
- 登録を終えなかったクライアントは、59 件すべて `connected=1 registered=0 server_peer_connected=0` でした。クライアント番号は 0 が 31 件、1 が 16 件、2 が 9 件、3 が 3 件です。
- 終了コードは、失敗がすべて 1 (CSV なし)、成功がすべて 0 (CSV あり) でした。
- 失敗は 5 回の run のどこでも起き、2 番目の run が最も多くなっています。失敗した起動の所要時間は 10.1 秒から 19.1 秒でした。

### p7 の反復 (Linux)

2026-12-07 に、統括が WSL で 250 回の反復を行いました (Oracle Linux 8 互換の WSL、GCC、porter 2644543 以降の main、`--cond` と `--port` だけを指定、反復中は WSL でほかのビルドとテストを実行しない)。

| 並び | 失敗した回 / 50 回 | p7 の起動ごとの失敗 |
| --- | --- | --- |
| 単独 | 4 (8%) | 4 / 50 |
| p6 から p7 (同じポート) | 13 (26%) | 13 / 50 (p6 は 0 / 50) |
| p6 から p7 (別のポート) | 10 (20%) | 10 / 50 (p6 は 0 / 50) |
| p7 から p7 (同じポート) | 15 (30%) | 17 / 100 |
| p7 から p7 (別のポート) | 17 (34%) | 19 / 100 |

- p7 の起動ごとの失敗は 350 回中 63 回 (18%) で、Windows とほぼ同じです。p6 は 100 回すべて成功しました。
- 失敗の表示は、すべて `[P7] stage=register_incomplete` でした (`pending=1/4` が 55 件、`pending=2/4` が 8 件)。
- 登録を終えなかったクライアントは、71 件すべて `connected=1 registered=0` でした。クライアント番号は 0 が 6 件、1 が 15 件、2 が 43 件、3 が 7 件で、Windows (0 に偏る) とは偏り方が異なります。
- 終了コードと CSV の生成の有無は、すべての起動で対応していました (失敗は 1 で CSV なし、成功は 0 で CSV あり)。

### p7 の失敗の原因の確定 (Linux)

`porter-bench.cc` に一時的な診断 (期限切れのときにサーバーの接続済みピア数を出す出力と、`--trace-level verbose`) を加えたビルドで確かめました。確認の後、一時的な変更は戻し、元のソースで作り直しています。

- 失敗した起動 (3 回) では、いずれもサーバーの接続済みピア数が 4 で、サーバーは 4 つのクライアントすべてを CONNECTED として認識していました。
- 失敗した 2 回を VERBOSE のトレースで取ったところ、どちらにもライブラリの `drop DATA elem while health_alive=0` が 1 回ずつ出ていました。成功した起動の多くでは出ていません。
- したがって、原因は、クライアントが CONNECTED になってから登録を送るまでの間に、サーバー側のピアがまだ CONNECTED になっておらず、登録の DATA がライブラリの仕様どおりに破棄されることです。p7 は登録を 1 回しか送らないため、期限まで回復しません。
- 失敗時の `server_peer_connected=0` は、登録を受けていないクライアントでは常に 0 になる診断の作りによる値で、サーバーの接続の状態を示していません。
- CONNECTED のコールバックに一時的に 20 ms の待機を入れた起動 (10 回) では失敗が起きず、競合の区間を広げての決定的な再現はできませんでした。原因の判断は、上の 2 つの観察 (接続済みピア数と破棄のトレース) に基づきます。
