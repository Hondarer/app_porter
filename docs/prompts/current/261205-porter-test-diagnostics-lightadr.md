<!--
生成元: agree-before-implement スキル
文書種別: 簡易 ADR (lightadr)
最終更新日時: 2026-12-05 16:45:00 JST
最終更新エージェント: claude code (Fable 5.2) / セッション ID: session_01KJc53R2XfgT46ezF35ydEq
稼働 OS: Linux (WSL)
上流文書: `261205-porter-test-diagnostics-overview.md` (全体管理文書)、`261205-porter-test-diagnostics-discussion.md` (検討用 Markdown)。いずれも削除されている場合があります。
再開手順: このファイルを開いたエージェントは、作業の前に agree-before-implement スキルを読み込んでください。上流文書の全体管理文書が存在する場合は、その再開手順に従って進行位置を確認します。存在しない場合は、この文書を単体の決定事項の記録として扱います。この文書は正式な ADR ではありません。正式な ADR への転記はユーザーが必要時に行うため、エージェントは依頼なしに転記や正式な ADR の作成・更新を行わないでください。最終更新エージェントのセッション情報や稼働 OS・最終更新日時が参照可能であれば再開時のコンテキストや環境差分の把握に利用し、別エージェントや別環境・別 OS からの引き継ぎ、担当変更によりセッションが見つからない場合も異常とせず、文書の記載から継続してください。
-->

# 261205 porter テストの命名と診断 簡易 ADR

ファイル名: `261205-porter-test-diagnostics-lightadr.md`

この文書は、検討で得られた事実、ユーザーの選択とコメント、およびそれらに基づく決定事項を、決定 1 件ごとにまとめた簡易 ADR (Architecture Decision Record: 設計判断の記録) です。正式な ADR ではなく、対案の比較や決定の影響の評価は記載していません。  
各決定の「決定」は、方針が変わるたびに書き換え、常に最新の決定だけを示します。変更の推移は「経緯」に時系列で記録します。

## 決定事項一覧

| 決定 ID | 題名 | 最終更新日 | 源泉 |
| --- | --- | --- | --- |
| [LADR-001](#ladr-001-命名を直す範囲) | 命名を直す範囲 | 2026-12-05 | [Q-001](261205-porter-test-diagnostics-discussion.md#q-001-命名を直す範囲)、[Q-008](261205-porter-test-diagnostics-discussion.md#q-008-先頭が大文字のスイート名)、[Q-010](261205-porter-test-diagnostics-discussion.md#q-010-例示用のテストの名前) |
| [LADR-002](#ladr-002-命名の規則の正本への明記) | 命名の規則の正本への明記 | 2026-12-05 | [Q-002](261205-porter-test-diagnostics-discussion.md#q-002-命名の規則の明記)、[Q-007](261205-porter-test-diagnostics-discussion.md#q-007-ハイフンを含むコマンドのテストの名前)、[Q-010](261205-porter-test-diagnostics-discussion.md#q-010-例示用のテストの名前) |
| [LADR-003](#ladr-003-待ち受けの失敗の診断の範囲) | 待ち受けの失敗の診断の範囲 | 2026-12-05 | [Q-003](261205-porter-test-diagnostics-discussion.md#q-003-待ち受けの失敗の診断の範囲) |
| [LADR-004](#ladr-004-子プロセスの出力を示す処理の置き場所) | 子プロセスの出力を示す処理の置き場所 | 2026-12-05 | [Q-004](261205-porter-test-diagnostics-discussion.md#q-004-子プロセスの出力を示す処理の置き場所) |
| [LADR-005](#ladr-005-p7-の失敗への対処の範囲) | p7 の失敗への対処の範囲 | 2026-12-05 | [Q-005](261205-porter-test-diagnostics-discussion.md#q-005-p7-の失敗への対処の範囲) |
| [LADR-006](#ladr-006-p7-の原因調査の実行環境) | p7 の原因調査の実行環境 | 2026-12-05 | [Q-006](261205-porter-test-diagnostics-discussion.md#q-006-p7-の原因調査の実行環境) |
| [LADR-007](#ladr-007-複数のスイートを持つファイルの分割) | 複数のスイートを持つファイルの分割 | 2026-12-05 | [Q-009](261205-porter-test-diagnostics-discussion.md#q-009-複数のスイートを持つファイルの分割) |

## LADR-001 命名を直す範囲

決定者: Tetsuo Honda  
最終更新日: 2026-12-05

### 背景と課題

対策元の課題は、porter の `tcp_allocation_failure_test.cc` の 1 ファイルだけを対象にしていました。調査で同じ形の不適合がほかにも見つかったため、テストのファイル名、スイート名、ディレクトリ名を lowerCamelCase に直す範囲を決める必要がありました。

### 得られた事実

質問の時点で示した事実 (2026-12-05、ルート 6284ce14 の作業ツリー):

- porter の不適合は 4 か所です (`test/src/integration/porterSendRecvTest/tcp_allocation_failure_test.cc`、`test/src/libporter/auth_test/`、`test/src/libporter/potr_peer_disconnect_test/`、`test/src/libporter/potr_service_send_test/`)。
- `auth_test/data/` の証明書を、`test/src/integration/certificateTest/certificate_test_support.h`、`bin/interop_matrix.py`、`bin_test/test_interop_matrix.py`、`docs/interop-test.md` が参照します。
- cplat に、ディレクトリ名とファイル名に `_` が残るテストが 4 件あります (`trace_etwTest`、`trace_etw_sessionTest`、`trace_fileTest`、`trace_syslogTest`)。ルートの app にも、`override-sample` の `libbase_lifecycleTest`、`tutorial` の `param-test1.cc` などがあります。

最終仕様の作成の前に行った全件の走査で得た事実 (2026-12-05、ルート 5b6312c5、porter 024d068、cplat 55a19892、testfw ccd54c1。Git 管理下の `test/` 配下で `TEST` 系のマクロを含む `.cc` の 370 本を、正規表現で走査):

- `_` を含むディレクトリ名またはファイル名は、porter が 4 か所、cplat が 4 ディレクトリ (`.cc` は 7 本。うち `_` を含むファイル名は 4 本)、`override-sample` が 1 ディレクトリです。質問の時点の記載と一致します。
- 質問の時点で件数を示していなかった形が、ほかに 4 種類あります。
    - ハイフンを含むディレクトリ名とファイル名 (コマンド名に `Test` を付けた名前。スイート名は `-` を `_` に置き換えた名前): cplat の `test/src/cmd/` の 12 ディレクトリ (`argparser-sampleTest` から `trace-cliTest`)、ルートの app の 7 ディレクトリ (`calc` 1、`override-sample` 2、`service-sample` 1、`string-catalog-sample` 3)。対象ソースはコマンドの `.c` で、ソースのファイル名がハイフンを含みます。
    - 先頭が大文字のスイート名: `struct-meta` の 3 本 (`JsonDecodeTest`、`JsonEncodeTest`、`StructMetaPatchTest`)、`process-orchestration-sample` の `ipcUnitTest.cc` (`IpcBackendTest`、`IpcLinuxRawTest`)。
    - 例示用のテスト: `tutorial` の `test/src/param-test/` (3 本。スイートは `ParamTest1Test` など) と `test/src/static-access/` (1 本。スイートは `test_static_access`)、`subfolder-sample` の `subfolder-sampleTest/` (3 本。うち 2 本は名前が `_a` と `_b` で終わる)。
    - 名前は lowerCamelCase で、1 ファイルに複数のスイートがあるファイル: porter の 4 本 (`potrRecvThreadTest.cc`、`potrSendQueueTest.cc`、`potrSendThreadTest.cc`、`potrServiceOpenTest.cc`)、cplat の 14 本。
- `tutorial` の `test/src/static-access/` は、`framework/testfw/docs/how-to-test.md` の 161 行目が、静的関数のテストの置き場所の例として名前を挙げています。
- cjson、sqlite、lua、zlib、openssl、testfw のテストには、上記のどの形も見つかりません。

### 決定

次のテストの名前を、この案件で規範に合わせて直します。

- `_` を含むディレクトリ名やファイル名: porter の 4 か所、cplat の 4 ディレクトリ (`trace_etwTest`、`trace_etw_sessionTest`、`trace_fileTest`、`trace_syslogTest`)、`override-sample` の `libbase_lifecycleTest`。
- 先頭が大文字のスイート名: `struct-meta` の 3 本と、`process-orchestration-sample` の `ipcUnitTest.cc` の 4 本。`ipcUnitTest.cc` は 3 スイートのため、スイートごとのファイルへ分割します。
- 例示用のテスト: `tutorial` の `param-test/` と `static-access/`、`subfolder-sample` の `subfolder-sampleTest/`。名前への参照 (`framework/testfw/docs/how-to-test.md`、`.vscode/c_cpp_properties.json`、`app/tutorial/README.md`) も更新します。

ハイフンを含むコマンドのテストの 19 ディレクトリは、改名しません (LADR-002)。

cplat への書き込みは、案件 261204-managed-system のコミットの後に行います。ルートの app のテストへの書き込みは、案件 261205-test-tag-placement の一括の変更より先に行います。`ipcUnitTest.cc` は、案件 261205-process-orchestration-sample-backlog-phase3 の移設の対象でもあるため、この案件の修正を先に入れます。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-05 09:05 | [Q-001](261205-porter-test-diagnostics-discussion.md#q-001-命名を直す範囲) | C: porter に加え、cplat とルートの app の不適合も直す | なし | 新規に決定 |
| 2026-12-05 12:40 | 最終仕様の作成の前の全件の走査 (エージェントの調査) | なし | なし | 決定を補足 (質問の時点で示していない形の扱いが未決定であることを追記。追加の Q での確認を統括へ報告) |
| 2026-12-05 16:26 | [Q-008](261205-porter-test-diagnostics-discussion.md#q-008-先頭が大文字のスイート名) | A: 4 本とも、この案件で直す (推奨は B: `struct-meta` の 3 本だけを直し、`ipcUnitTest.cc` は移設の案件で直す) | なし | 決定を補足 (先頭が大文字のスイート名の 4 本を範囲に追加。未決定の記載を解消) |
| 2026-12-05 16:26 | [Q-010](261205-porter-test-diagnostics-discussion.md#q-010-例示用のテストの名前) | A: 規範に合わせて改名し、参照 (`how-to-test.md`、`.vscode/c_cpp_properties.json`、`app/tutorial/README.md`) も更新する (推奨はなし) | なし | 決定を補足 (例示用のテストの 3 ディレクトリを範囲に追加) |

## LADR-002 命名の規則の正本への明記

決定者: Tetsuo Honda  
最終更新日: 2026-12-05

### 背景と課題

テスト ファイル名とスイート名を lowerCamelCase で `Test` を付けた名前にする規則は、正本の例から読み取れるだけでした。規則を明記しないまま名前を直すと、直す根拠が例だけになるため、正本に明記するかどうかを決める必要がありました。

### 得られた事実

- `framework/testfw/docs/how-to-test.md` の「ディレクトリ名を対象ソースに一致させる」(88〜91 行目) は、ディレクトリ名を「対象ソースのファイル名を lowerCamelCase 化して `Test` を付けた名前」と定めています。
- 同じ文書の「テスト ファイルとスイート名を一致させる」(93〜108 行目) は、ファイル名とスイート名を「一致させ、1 ファイルに 1 スイートのみを配置します」と定めています。lowerCamelCase であることは、例 (`sampleFooTest.cc` と `TEST_F(sampleFooTest, ...)`) から読み取れるだけです。
- `tcp_allocation_failure_test.cc` は、ファイル名とスイート名が一致しており、明記された規則には違反していません。
- ハイフンを含むコマンドのテストは、ディレクトリ名とファイル名が「ソースのファイル名 + `Test`」です (例: `argparser-sample.c` に対する `argparser-sampleTest/argparser-sampleTest.cc`)。スイート名は、19 ディレクトリのうち 17 が `-` を `_` に置き換えた名前です。`calc` の `shared-and-static-calcTest.cc` は `shared_and_static_addTest`、`service-sample` の `service-sampleTest.cc` は `serviceSampleTest` です (2026-12-05 の走査)。
- 同じ文書の 161 行目は、静的関数のテストの置き場所の例に `app/example/test/src/static-access/` を挙げています。

### 決定

`framework/testfw/docs/how-to-test.md` の「テスト ファイルとスイート名を一致させる」の節に、テスト ファイル名とスイート名を lowerCamelCase で末尾に `Test` を付けた名前とする規則を明記します。

対象ソースのファイル名がハイフンを含む場合 (コマンドなど) の規則も、同じ文書に明記します。ディレクトリ名とファイル名は「ソースのファイル名 + `Test`」とし、スイート名はハイフンをアンダースコアに置き換えた名前とします。ハイフンを含むコマンドのテストの 19 ディレクトリ (cplat 12、ルートの app 7) は改名しません。`calc` と `service-sample` のスイート名は、この規則に合わせて直します。

同じ文書が静的関数のテストの置き場所の例に挙げている `static-access/` の名前は、例示用のテストの改名 (LADR-001) に合わせて更新します。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-05 09:05 | [Q-002](261205-porter-test-diagnostics-discussion.md#q-002-命名の規則の明記) | A: `how-to-test.md` に規則を明記する | なし | 新規に決定 |
| 2026-12-05 16:26 | [Q-007](261205-porter-test-diagnostics-discussion.md#q-007-ハイフンを含むコマンドのテストの名前) | B: 改名せず、ハイフンを含むソースのテストの名前の規則を `how-to-test.md` に明記する | 「ソース ファイル名+Test であれば問題ないので、B」 | 決定を補足 (ハイフンを含むソースのテストの規則と、`calc` と `service-sample` のスイート名の修正を追加) |
| 2026-12-05 16:26 | [Q-010](261205-porter-test-diagnostics-discussion.md#q-010-例示用のテストの名前) | A: 規範に合わせて改名し、参照も更新する | なし | 決定を補足 (`static-access/` の例の更新を追加) |

## LADR-003 待ち受けの失敗の診断の範囲

決定者: Tetsuo Honda  
最終更新日: 2026-12-05

### 背景と課題

`porter-test` を子プロセスとして使う結合テストで、子プロセスが待ち受けの開始に失敗しても、理由がテストの出力に出ません。テストだけを変えるか、コマンドの出力も変えるかを決める必要がありました。

### 得られた事実

- `app/porter/test/src/integration/porterSendRecvTest/porterSendRecvTest.cc` の 360〜362 行目は、`tryWaitForOutput(recv_h_, "受信待機中", 5000)` を `ASSERT_TRUE` で確かめます。期限切れのときは `ASSERT_TRUE` の失敗だけが報告され、子プロセスの標準出力と標準エラーは表示されません。
- `app/porter/test/src/` で `"受信待機中"` を含む行は 23 か所です (2026-12-05、porter 024d068 で再確認)。
- ログ レベル (`-l`) を指定している起動は、85 か所のうち 5 か所です (質問の時点の調査)。
- `app/porter/prod/src/cmd/porter-test/porter-test.c` は、サービスを開けなかった場合に、ログ レベルによらず標準エラーへ `エラー: サービス N を開けませんでした (POTR_ERR_...)。` の形のメッセージを出します (1862〜1883 行目の付近)。OS のエラーはトレースにだけ出るため、`-l ERROR` 以上を指定しないと表示されません。

### 決定

テストの診断だけを改善します。子プロセスの起動に `-l ERROR` を指定し、待機が失敗したときに、子プロセスの標準出力と標準エラーをテストの失敗のメッセージへ出します。`porter-test` の出力の契約は変えません。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-05 09:05 | [Q-003](261205-porter-test-diagnostics-discussion.md#q-003-待ち受けの失敗の診断の範囲) | A: テストの診断だけを改善する (子プロセスに `-l ERROR` を指定し、待機の失敗時に子プロセスの出力を示す) | なし | 新規に決定 |

## LADR-004 子プロセスの出力を示す処理の置き場所

決定者: Tetsuo Honda  
最終更新日: 2026-12-05

### 背景と課題

待機の失敗時に子プロセスの標準出力と標準エラーを示す処理を、porter のテストの中に置くか、testfw のプロセス制御の共通の機能にするかを決める必要がありました。

### 得られた事実

- 子プロセスの制御は、`framework/testfw/include/processController.h` が提供しています。`tryWaitForOutput()` は、期限切れのときに `false` を返すだけで、出力は示しません。出力は `getStderr()` などで別に取得できます。
- porter のテストの共通ヘッダーは `app/porter/test/include/` にあります (`porter_test_helper.h` など 5 本)。

### 決定

porter のテストの共通ヘッダー (`app/porter/test/include/`) に、待機と失敗時の出力の提示をまとめた補助関数を置き、`"受信待機中"` を待つ箇所を置き換えます。testfw のプロセス制御は変えません。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-05 09:05 | [Q-004](261205-porter-test-diagnostics-discussion.md#q-004-子プロセスの出力を示す処理の置き場所) | A: porter のテストの共通ヘッダーに補助関数を置く | なし | 新規に決定 |

## LADR-005 p7 の失敗への対処の範囲

決定者: Tetsuo Honda  
最終更新日: 2026-12-05

### 背景と課題

`porter-bench` の p7 は、p6 や別の p7 の直後に起動すると、`[P7] stage=connect_or_register failed` で失敗することがあります。原因は未調査です。失敗のメッセージの分離、原因の調査、回避のどこまでを行うかを決める必要がありました。

### 得られた事実

- 過去の記録は、Windows で 3 回、Linux で 1 回です (対策元の残課題一覧の BL-012)。
- `app/porter/prod/src/cmd/porter-bench/porter-bench.cc` は、サーバーとクライアントの `potr_service_open()` の失敗を、段階とエラーの名前を分けて出力します (4054 行目の `stage=open_server`、4069 行目の `stage=open_client_%u`)。
- その後の登録のメッセージの送信と、全クライアントの接続・登録の完了の待機は、共通の期限 (`kConnectRecvTimeout`、10 秒。251 行目と 4079 行目) を使います。失敗は、4122 行目の `[P7] stage=connect_or_register failed` の 1 行にまとめられます。

### 決定

失敗のメッセージを、送信の失敗 (クライアント番号とエラーの名前)、送信の期限切れ、接続の未完了、登録の未完了に分け、止まったクライアントの状態を出力します。そのうえで、単独の p7、p6 から p7、p7 から p7 を、同じポートと別のポートで反復して失敗率を記録し、原因を調べます。

原因が特定できた場合の修正は、内容を確認する Q を追加してから行います。反復で再現しなかった場合は、診断を追加済みで再発待ちの状態で完了とし、その旨を残課題一覧に記録します。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-05 09:05 | [Q-005](261205-porter-test-diagnostics-discussion.md#q-005-p7-の失敗への対処の範囲) | A: 失敗のメッセージを分離し、連続実行で原因を調べる | なし | 新規に決定 |

## LADR-006 p7 の原因調査の実行環境

決定者: Tetsuo Honda  
最終更新日: 2026-12-05

### 背景と課題

p7 の失敗は Windows で多く起きています。一方、エージェントが自走できる環境は Linux (WSL) です。原因の調査の反復を、どの環境で行うかを決める必要がありました。

### 得られた事実

- p7 の失敗の過去の記録は、Windows が 3 回、Linux が 1 回です (対策元の残課題一覧の BL-012)。
- Windows での実行は、Windows 側のセッションへの依頼が必要です。

### 決定

Linux (WSL) に加え、Windows 側のセッションにも同じ反復の実行を依頼します。Windows 側のセッションの作業の順序は、統括が調整します。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-05 09:05 | [Q-006](261205-porter-test-diagnostics-discussion.md#q-006-p7-の原因調査の実行環境) | B: Windows 側のセッションにも反復を依頼する | なし | 新規に決定 |

## LADR-007 複数のスイートを持つファイルの分割

決定者: Tetsuo Honda  
最終更新日: 2026-12-05

### 背景と課題

名前は規範に合っていて、1 ファイルに複数のスイートを持つテスト ファイルが、全件の走査で見つかりました。命名とは別の規則 (1 ファイルに 1 スイート) への不適合のため、この案件でスイートごとのファイルへ分割するかどうかを決める必要がありました。

### 得られた事実

- `framework/testfw/docs/how-to-test.md` の 98 行目は、「テスト ファイル名とスイート名 (`TEST_F` の第 1 引数) は一致させ、1 ファイルに 1 スイートのみを配置します」と定めています。
- 該当は 18 本です (2026-12-05 の走査。ルート 71e500cb、porter 0ac3525、cplat 309b218b で再確認)。porter は `test/src/libporter/` の 4 本 (`potrRecvThreadTest.cc`、`potrSendQueueTest.cc`、`potrSendThreadTest.cc`、`potrServiceOpenTest.cc`)、cplat は `test/src/libcplatTest/` の 13 本と `test/src/integration/` の 1 本 (`etwSessionIntegrationTest.cc`) です。
- cplat の 14 本のうち、Windows だけでビルドされるのは `accountLsaWindowsTest.cc` と `serviceWindowsTest.cc` (`makepart.mk` の `SKIP_BUILD = LINUX`)、および `etwSessionIntegrationTest.cc` (ファイル全体が `#if defined(PLATFORM_WINDOWS)`) です。
- サブ手順の定義は、同じテスト ディレクトリの別のファイルと、相対パスで取り込む補助ヘッダーから参照できます (`framework/testfw/docs/test-subprocedures.md` の 32〜33 行目)。

### 決定

18 本を、この案件ですべてスイートごとのファイルへ分割します。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-05 16:26 | [Q-009](261205-porter-test-diagnostics-discussion.md#q-009-複数のスイートを持つファイルの分割) | A: 18 本を、この案件ですべて分割する (推奨は B: この案件では分割せず、残課題一覧へ送る) | なし | 新規に決定 |
