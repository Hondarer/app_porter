<!--
生成元: agree-before-implement スキル
文書種別: 簡易 ADR (lightadr)
最終更新日時: 2026-12-06 13:40:00 JST
最終更新エージェント: claude code (Opus 5.5) / セッション ID: session_01KJc53R2XfgT46ezF35ydEq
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
| [LADR-001](#ladr-001-命名を直す範囲) | 命名を直す範囲 | 2026-12-06 | [Q-001](261205-porter-test-diagnostics-discussion.md#q-001-命名を直す範囲)、[Q-008](261205-porter-test-diagnostics-discussion.md#q-008-先頭が大文字のスイート名)、[Q-010](261205-porter-test-diagnostics-discussion.md#q-010-例示用のテストの名前)、[Q-011](261205-porter-test-diagnostics-discussion.md#q-011-param-test-の新しい名前)、[Q-012](261205-porter-test-diagnostics-discussion.md#q-012-static-access-の新しい名前)、[Q-013](261205-porter-test-diagnostics-discussion.md#q-013-subfolder-sample-のテストの新しい名前)、[Q-020](261205-porter-test-diagnostics-discussion.md#q-020-override-sampleiotest-の名前の扱い)、[Q-021](261205-porter-test-diagnostics-discussion.md#q-021-override-sample-のテストを規則に合わせる形)、[Q-023](261205-porter-test-diagnostics-discussion.md#q-023-staticaccesstest-の規則との違いの書き方) |
| [LADR-002](#ladr-002-命名の規則の正本への明記) | 命名の規則の正本への明記 | 2026-12-06 | [Q-002](261205-porter-test-diagnostics-discussion.md#q-002-命名の規則の明記)、[Q-007](261205-porter-test-diagnostics-discussion.md#q-007-ハイフンを含むコマンドのテストの名前)、[Q-010](261205-porter-test-diagnostics-discussion.md#q-010-例示用のテストの名前)、[Q-012](261205-porter-test-diagnostics-discussion.md#q-012-static-access-の新しい名前)、[Q-023](261205-porter-test-diagnostics-discussion.md#q-023-staticaccesstest-の規則との違いの書き方) |
| [LADR-003](#ladr-003-待ち受けの失敗の診断の範囲) | 待ち受けの失敗の診断の範囲 | 2026-12-06 | [Q-003](261205-porter-test-diagnostics-discussion.md#q-003-待ち受けの失敗の診断の範囲)、[Q-016](261205-porter-test-diagnostics-discussion.md#q-016--l-error-を加える起動の範囲) |
| [LADR-004](#ladr-004-子プロセスの出力を示す処理の置き場所) | 子プロセスの出力を示す処理の置き場所 | 2026-12-05 | [Q-004](261205-porter-test-diagnostics-discussion.md#q-004-子プロセスの出力を示す処理の置き場所) |
| [LADR-005](#ladr-005-p7-の失敗への対処の範囲) | p7 の失敗への対処の範囲 | 2026-12-06 | [Q-005](261205-porter-test-diagnostics-discussion.md#q-005-p7-の失敗への対処の範囲)、[Q-014](261205-porter-test-diagnostics-discussion.md#q-014-p7-の反復の回数)、[Q-015](261205-porter-test-diagnostics-discussion.md#q-015-p7-の反復で使うオプション) |
| [LADR-006](#ladr-006-p7-の原因調査の実行環境) | p7 の原因調査の実行環境 | 2026-12-05 | [Q-006](261205-porter-test-diagnostics-discussion.md#q-006-p7-の原因調査の実行環境) |
| [LADR-007](#ladr-007-複数のスイートを持つファイルの分割) | 複数のスイートを持つファイルの分割 | 2026-12-06 | [Q-009](261205-porter-test-diagnostics-discussion.md#q-009-複数のスイートを持つファイルの分割)、[Q-017](261205-porter-test-diagnostics-discussion.md#q-017-分割で設ける共有のヘッダーの名前)、[Q-018](261205-porter-test-diagnostics-discussion.md#q-018-auth_test-の分割後のスイート名) |
| [LADR-008](#ladr-008-改名と分割のコミットの分け方) | 改名と分割のコミットの分け方 | 2026-12-06 | [Q-019](261205-porter-test-diagnostics-discussion.md#q-019-改名と分割のコミットの分け方) |
| [LADR-009](#ladr-009-ディレクトリ名と対象ソースの対応の是正) | ディレクトリ名と対象ソースの対応の是正 | 2026-12-06 | [Q-022](261205-porter-test-diagnostics-discussion.md#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) |

## LADR-001 命名を直す範囲

決定者: Tetsuo Honda  
最終更新日: 2026-12-06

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

最終仕様の案の監査と追加の Q の調査で得た事実 (2026-12-05 から 2026-12-06、ルート 71e500cb から b22771a6):

- `tutorial` の `param-test/` は `makepart.mk` を持たず、対象ソースがありません。各ファイルは、試験対象のクラス (`ParamTest1` など) をファイルの中で定義しています。
- `tutorial` の `static-access/` の対象ソースは `sample-static-lib/samplestatic.c` です。
- `subfolder-sample` の `subfolder-sampleTest/` は、ライブラリ `libsubfolder-sample` の 3 本のソース (`func.c`、`subfolder_a/func_a.c`、`subfolder_b/func_b.c`) を、サブフォルダーごとの `makelocal.mk` で 1 つの実行ファイルにまとめて試験します。ハイフンを含むのはライブラリ名で、ソースのファイル名ではありません。
- `override-sample` の `cmd/override-sampleTest/` は、`TEST_SRCS` を持たず、ビルド済みのコマンドを子プロセスとして起動する結合の試験 (7 件) です。`cmd/override-sampleIoTest/` は、`override-sample.c` を対象ソースとし、mock で標準出力の失敗を注入する単体の試験 (9 件) です。
- `TEST_SRCS` を持たない結合の試験は、porter、cplat、process-orchestration-sample、string-catalog-sample では `test/src/integration/` に置かれています (2026-12-06、ルート b22771a6)。`override-sample` には `test/src/integration/` がありません。
- 規範の「ディレクトリ名を対象ソースに一致させる」に従うと、`static-access/` の名前は、対象ソース `samplestatic.c` から `samplestaticTest` です。

### 決定

次のテストの名前を、この案件で規範に合わせて直します。

- `_` を含むディレクトリ名やファイル名: porter の 4 か所、cplat の 4 ディレクトリ (`trace_etwTest`、`trace_etw_sessionTest`、`trace_fileTest`、`trace_syslogTest`)、`override-sample` の `libbase_lifecycleTest`。
- 先頭が大文字のスイート名: `struct-meta` の 3 本と、`process-orchestration-sample` の `ipcUnitTest.cc` の 4 本。`ipcUnitTest.cc` は 3 スイートのため、スイートごとのファイルへ分割します。
- 例示用のテスト: 次のとおり改名します。名前への参照 (`framework/testfw/docs/how-to-test.md`、`.vscode/c_cpp_properties.json`、`app/tutorial/README.md`) も更新します。
    - `tutorial` の `param-test/` は、ディレクトリを `paramTest/`、ファイルとスイートを `paramTest1Test`、`paramTest2Test`、`paramTest3Test` にします。試験対象のクラス (`ParamTest1` など) の名前は変えません。
    - `tutorial` の `static-access/` は、規範の「ディレクトリ名を対象ソースに一致させる」に従い、対象ソース `samplestatic.c` から `samplestaticTest/samplestaticTest.cc` (スイート `samplestaticTest`) にします。規則の例外は設けません。
    - `subfolder-sample` の `subfolder-sampleTest/` は、ディレクトリ名と `subfolder-sampleTest.cc` (スイート `subfolder_sampleTest`) を保ちます。`subfolder_a/subfolder-sampleTest_a.cc` を `subfolder-sampleATest.cc` (スイート `subfolder_sampleATest`)、`subfolder_b/subfolder-sampleTest_b.cc` を `subfolder-sampleBTest.cc` (スイート `subfolder_sampleBTest`) にします。単一の対象ソースを持たないテストとして扱います。
- `override-sample` のコマンドのテスト: 単体の試験 `cmd/override-sampleIoTest/` を `cmd/override-sampleTest/override-sampleTest.cc` (スイート `override_sampleTest`) に改め、結合の試験 `cmd/override-sampleTest/` を `integration/overrideSampleIntegrationTest/overrideSampleIntegrationTest.cc` (スイート `overrideSampleIntegrationTest`) へ移します。`test/src/integration/` とその `makefile` を新設します。

ハイフンを含むコマンドのテストの 19 ディレクトリは、`override-sample` の 2 つを除き、改名しません (LADR-002)。ディレクトリ名と対象ソースの対応の不適合の是正は、LADR-009 に記録します。

cplat への書き込みは、案件 261204-managed-system のコミットの後に行います。ルートの app のテストへの書き込みは、案件 261205-test-tag-placement の一括の変更より先に行います。`ipcUnitTest.cc` は、案件 261205-process-orchestration-sample-backlog-phase3 の移設の対象でもあるため、この案件の修正を先に入れます。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-05 09:05 | [Q-001](261205-porter-test-diagnostics-discussion.md#q-001-命名を直す範囲) | C: porter に加え、cplat とルートの app の不適合も直す | なし | 新規に決定 |
| 2026-12-05 12:40 | 最終仕様の作成の前の全件の走査 (エージェントの調査) | なし | なし | 決定を補足 (質問の時点で示していない形の扱いが未決定であることを追記。追加の Q での確認を統括へ報告) |
| 2026-12-05 16:26 | [Q-008](261205-porter-test-diagnostics-discussion.md#q-008-先頭が大文字のスイート名) | A: 4 本とも、この案件で直す (推奨は B: `struct-meta` の 3 本だけを直し、`ipcUnitTest.cc` は移設の案件で直す) | なし | 決定を補足 (先頭が大文字のスイート名の 4 本を範囲に追加。未決定の記載を解消) |
| 2026-12-05 16:26 | [Q-010](261205-porter-test-diagnostics-discussion.md#q-010-例示用のテストの名前) | A: 規範に合わせて改名し、参照 (`how-to-test.md`、`.vscode/c_cpp_properties.json`、`app/tutorial/README.md`) も更新する (推奨はなし) | なし | 決定を補足 (例示用のテストの 3 ディレクトリを範囲に追加) |
| 2026-12-06 11:18 | [Q-011](261205-porter-test-diagnostics-discussion.md#q-011-param-test-の新しい名前) | A: ディレクトリを `paramTest`、ファイルとスイートを `paramTest1Test` などにする (推奨) | なし | 決定を補足 (`param-test/` の新しい名前) |
| 2026-12-06 11:18 | [Q-012](261205-porter-test-diagnostics-discussion.md#q-012-static-access-の新しい名前) | B: `staticAccessTest/staticAccessTest.cc`、スイート `staticAccessTest` にする (推奨は A: `samplestaticTest`) | なし | 決定を補足 (`static-access/` の新しい名前と、規範の例外としての扱い) |
| 2026-12-06 11:18 | [Q-013](261205-porter-test-diagnostics-discussion.md#q-013-subfolder-sample-のテストの新しい名前) | A: ディレクトリ名を保ち、`subfolder-sampleATest.cc` と `subfolder-sampleBTest.cc` にする (推奨) | なし | 決定を補足 (`subfolder-sample` の新しい名前) |
| 2026-12-06 11:18 | [Q-020](261205-porter-test-diagnostics-discussion.md#q-020-override-sampleiotest-の名前の扱い) | C: 2 つのディレクトリの役割を調べたうえで、規則に合う形へ改名または統合する (推奨はなし) | なし | 決定を補足 (`override-sampleIoTest` を範囲に追加。具体的な形は追加の Q-021 で確認) |
| 2026-12-06 13:07 | [Q-021](261205-porter-test-diagnostics-discussion.md#q-021-override-sample-のテストを規則に合わせる形) | B: 単体の試験を `override-sampleTest/override-sampleTest.cc` (スイート `override_sampleTest`) にし、結合の試験を `integration/overrideSampleIntegrationTest/` (スイート `overrideSampleIntegrationTest`) へ移す (推奨) | なし | 決定を補足 (`override-sample` のコマンドのテストの形を確定) |
| 2026-12-06 13:07 | [Q-023](261205-porter-test-diagnostics-discussion.md#q-023-staticaccesstest-の規則との違いの書き方) | D: その他 (推奨は B) | 「app/tutorial/test/src/static-access/ を規範に合わせることを優先したい。」 | 決定を変更 ([Q-012](261205-porter-test-diagnostics-discussion.md#q-012-static-access-の新しい名前) の回答 B による `staticAccessTest` と、規範の例外としての扱いを廃止し、規則どおりの `samplestaticTest` に置き換え) |

## LADR-002 命名の規則の正本への明記

決定者: Tetsuo Honda  
最終更新日: 2026-12-06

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

同じ文書が静的関数のテストの置き場所の例に挙げている `app/example/test/src/static-access/` は、例示用のテストの改名 (LADR-001) に合わせて、`app/tutorial/test/src/samplestaticTest/` に更新します。この名前は規則どおりのため、例外の注記は書きません。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-05 09:05 | [Q-002](261205-porter-test-diagnostics-discussion.md#q-002-命名の規則の明記) | A: `how-to-test.md` に規則を明記する | なし | 新規に決定 |
| 2026-12-05 16:26 | [Q-007](261205-porter-test-diagnostics-discussion.md#q-007-ハイフンを含むコマンドのテストの名前) | B: 改名せず、ハイフンを含むソースのテストの名前の規則を `how-to-test.md` に明記する | 「ソース ファイル名+Test であれば問題ないので、B」 | 決定を補足 (ハイフンを含むソースのテストの規則と、`calc` と `service-sample` のスイート名の修正を追加) |
| 2026-12-05 16:26 | [Q-010](261205-porter-test-diagnostics-discussion.md#q-010-例示用のテストの名前) | A: 規範に合わせて改名し、参照も更新する | なし | 決定を補足 (`static-access/` の例の更新を追加) |
| 2026-12-06 11:18 | [Q-012](261205-porter-test-diagnostics-discussion.md#q-012-static-access-の新しい名前) | B: `staticAccessTest` にする (推奨は A) | なし | 決定を補足 (例のパスを `staticAccessTest/` に確定。例外の書き方は追加の Q-023 で確認) |
| 2026-12-06 13:07 | [Q-023](261205-porter-test-diagnostics-discussion.md#q-023-staticaccesstest-の規則との違いの書き方) | D: その他 (推奨は B) | 「app/tutorial/test/src/static-access/ を規範に合わせることを優先したい。」 | 決定を変更 ([Q-012](261205-porter-test-diagnostics-discussion.md#q-012-static-access-の新しい名前) の回答 B による `staticAccessTest/` の例を廃止し、規則どおりの `samplestaticTest/` に置き換え。例外の注記は書かない) |

## LADR-003 待ち受けの失敗の診断の範囲

決定者: Tetsuo Honda  
最終更新日: 2026-12-06

### 背景と課題

`porter-test` を子プロセスとして使う結合テストで、子プロセスが待ち受けの開始に失敗しても、理由がテストの出力に出ません。テストだけを変えるか、コマンドの出力も変えるかを決める必要がありました。

### 得られた事実

- `app/porter/test/src/integration/porterSendRecvTest/porterSendRecvTest.cc` の 360〜362 行目は、`tryWaitForOutput(recv_h_, "受信待機中", 5000)` を `ASSERT_TRUE` で確かめます。期限切れのときは `ASSERT_TRUE` の失敗だけが報告され、子プロセスの標準出力と標準エラーは表示されません。
- `app/porter/test/src/` で `"受信待機中"` を含む行は 23 か所です (2026-12-05、porter 024d068 で再確認)。
- ログ レベル (`-l`) を指定している起動は、85 か所のうち 5 か所です (質問の時点の調査)。
- `app/porter/prod/src/cmd/porter-test/porter-test.c` は、サービスを開けなかった場合に、ログ レベルによらず標準エラーへ `エラー: サービス N を開けませんでした (POTR_ERR_...)。` の形のメッセージを出します (1862〜1883 行目の付近)。OS のエラーはトレースにだけ出るため、`-l ERROR` 以上を指定しないと表示されません。

### 決定

テストの診断だけを改善します。待機が失敗したときに、子プロセスの標準出力と標準エラーをテストの失敗のメッセージへ出します。`porter-test` の出力の契約は変えません。

`-l ERROR` は、`"受信待機中"` を待つ対象の受信側の起動のうち、`-l` を指定していないものだけに加えます。`-l` を指定している起動と、送信側の起動は変えません。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-05 09:05 | [Q-003](261205-porter-test-diagnostics-discussion.md#q-003-待ち受けの失敗の診断の範囲) | A: テストの診断だけを改善する (子プロセスに `-l ERROR` を指定し、待機の失敗時に子プロセスの出力を示す) | なし | 新規に決定 |
| 2026-12-06 11:18 | [Q-016](261205-porter-test-diagnostics-discussion.md#q-016--l-error-を加える起動の範囲) | A: `"受信待機中"` を待つ対象の受信側の起動だけに加える (推奨) | なし | 決定を補足 (`-l ERROR` を加える起動の範囲) |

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
最終更新日: 2026-12-06

### 背景と課題

`porter-bench` の p7 は、p6 や別の p7 の直後に起動すると、`[P7] stage=connect_or_register failed` で失敗することがあります。原因は未調査です。失敗のメッセージの分離、原因の調査、回避のどこまでを行うかを決める必要がありました。

### 得られた事実

- 過去の記録は、Windows で 3 回、Linux で 1 回です (対策元の残課題一覧の BL-012)。
- `app/porter/prod/src/cmd/porter-bench/porter-bench.cc` は、サーバーとクライアントの `potr_service_open()` の失敗を、段階とエラーの名前を分けて出力します (4054 行目の `stage=open_server`、4069 行目の `stage=open_client_%u`)。
- その後の登録のメッセージの送信と、全クライアントの接続・登録の完了の待機は、共通の期限 (`kConnectRecvTimeout`、10 秒。251 行目と 4079 行目) を使います。失敗は、4122 行目の `[P7] stage=connect_or_register failed` の 1 行にまとめられます。
- 過去に p7 が失敗したときの試行の総数、オプション、ポートは記録がなく、失敗の頻度は分かっていません。`app/porter/docs/performance-measurement.md` の p7 の実行例は、オプションの既定値 (`--clients 4 --stalled-clients 1 --bytes 1000 --count 10000`) と同じです。

### 決定

失敗のメッセージを、送信の失敗 (クライアント番号とエラーの名前)、送信の期限切れ、接続の未完了、登録の未完了に分け、止まったクライアントの状態を出力します。そのうえで、単独の p7、p6 から p7、p7 から p7 を、同じポートと別のポートで反復して失敗率を記録し、原因を調べます。

反復は、5 つの並び (単独、p6 から p7 の同じポートと別のポート、p7 から p7 の同じポートと別のポート) を、それぞれ 50 回行います。1 つの環境で 250 回です。`porter-bench` には `--cond` と `--port` だけを指定し、ほかのオプションは既定値にします。

原因が特定できた場合の修正は、内容を確認する Q を追加してから行います。反復で再現しなかった場合は、診断を追加済みで再発待ちの状態で完了とし、その旨を残課題一覧に記録します。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-05 09:05 | [Q-005](261205-porter-test-diagnostics-discussion.md#q-005-p7-の失敗への対処の範囲) | A: 失敗のメッセージを分離し、連続実行で原因を調べる | なし | 新規に決定 |
| 2026-12-06 11:18 | [Q-014](261205-porter-test-diagnostics-discussion.md#q-014-p7-の反復の回数) | C: 並びごとに 50 回 (環境ごとに 250 回) (推奨はなし) | なし | 決定を補足 (反復の回数) |
| 2026-12-06 11:18 | [Q-015](261205-porter-test-diagnostics-discussion.md#q-015-p7-の反復で使うオプション) | A: `--cond` と `--port` だけを指定し、ほかは既定値にする (推奨) | なし | 決定を補足 (反復で使うオプション) |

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
最終更新日: 2026-12-06

### 背景と課題

名前は規範に合っていて、1 ファイルに複数のスイートを持つテスト ファイルが、全件の走査で見つかりました。命名とは別の規則 (1 ファイルに 1 スイート) への不適合のため、この案件でスイートごとのファイルへ分割するかどうかを決める必要がありました。

### 得られた事実

- `framework/testfw/docs/how-to-test.md` の 98 行目は、「テスト ファイル名とスイート名 (`TEST_F` の第 1 引数) は一致させ、1 ファイルに 1 スイートのみを配置します」と定めています。
- 該当は 18 本です (2026-12-05 の走査。ルート 71e500cb、porter 0ac3525、cplat 309b218b で再確認)。porter は `test/src/libporter/` の 4 本 (`potrRecvThreadTest.cc`、`potrSendQueueTest.cc`、`potrSendThreadTest.cc`、`potrServiceOpenTest.cc`)、cplat は `test/src/libcplatTest/` の 13 本と `test/src/integration/` の 1 本 (`etwSessionIntegrationTest.cc`) です。
- cplat の 14 本のうち、Windows だけでビルドされるのは `accountLsaWindowsTest.cc` と `serviceWindowsTest.cc` (`makepart.mk` の `SKIP_BUILD = LINUX`)、および `etwSessionIntegrationTest.cc` (ファイル全体が `#if defined(PLATFORM_WINDOWS)`) です。
- サブ手順の定義は、同じテスト ディレクトリの別のファイルと、相対パスで取り込む補助ヘッダーから参照できます (`framework/testfw/docs/test-subprocedures.md` の 32〜33 行目)。
- 共有の定義を移すヘッダーの名前の付け方は、規範に定めがありません。既存の例は、フィクスチャのクラス名の形 (cplat の `traceFileRegistryTest.h`) と、snake_case の形 (porter の `certificate_test_support.h`) です。
- porter の `auth_test.cc` の 4 つのスイートは、`auth_test`、`auth_success_test`、`auth_rejection_test`、`auth_transport_test` です。対象ソースは `prod/libsrc/porter/security/potr_auth.c` です。

### 決定

18 本を、この案件ですべてスイートごとのファイルへ分割します。

複数のスイートが共有する定義は、同じテスト ディレクトリの `<元のファイル名のベース>Support.h` (例: `potrSendThreadTestSupport.h`) へ移します。既存のヘッダー (`traceFileRegistryTest.h` など) は改名せず、そのまま使います。

porter の `auth_test.cc` の 4 つのスイートは、`potrAuthTest`、`potrAuthSuccessTest`、`potrAuthRejectionTest`、`potrAuthTransportTest` (ファイルも同名) にします。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-05 16:26 | [Q-009](261205-porter-test-diagnostics-discussion.md#q-009-複数のスイートを持つファイルの分割) | A: 18 本を、この案件ですべて分割する (推奨は B: この案件では分割せず、残課題一覧へ送る) | なし | 新規に決定 |
| 2026-12-06 11:18 | [Q-017](261205-porter-test-diagnostics-discussion.md#q-017-分割で設ける共有のヘッダーの名前) | A: `<元のファイル名のベース>Support.h` にする (推奨) | なし | 決定を補足 (共有のヘッダーの名前) |
| 2026-12-06 11:18 | [Q-018](261205-porter-test-diagnostics-discussion.md#q-018-auth_test-の分割後のスイート名) | A: `potrAuthTest`、`potrAuthSuccessTest`、`potrAuthRejectionTest`、`potrAuthTransportTest` にする (推奨) | なし | 決定を補足 (`auth_test` の分割後のスイート名) |

## LADR-008 改名と分割のコミットの分け方

決定者: Tetsuo Honda  
最終更新日: 2026-12-06

### 背景と課題

この案件は、4 つのリポジトリ (testfw、porter、cplat、ルート) で、ディレクトリの改名と、20 本から 50 本への分割を行います。改名と分割を同じコミットに入れると、Git が改名を検出しにくくなり、差分のレビューで名前の置換と内容の移動を見分けにくくなるため、コミットの分け方を決める必要がありました。

### 得られた事実

- コミットは統括が行います。
- 分割するファイルには、3000 行を超えるもの (`potrServiceOpenTest.cc`、`pinnedPromptTest.cc`、`serviceLinuxTest.cc`) があります。

### 決定

リポジトリごとに、改名のコミットと分割のコミットを分けます (porter、cplat、ルートで 2 つずつ。porter はこのほかに、結合テストの診断と p7 の診断のコミット)。改名のコミットの時点でも、ビルドとテストが通る状態にします。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-06 11:18 | [Q-019](261205-porter-test-diagnostics-discussion.md#q-019-改名と分割のコミットの分け方) | A: リポジトリごとに、改名のコミットと分割のコミットを分ける (推奨) | なし | 新規に決定 |

## LADR-009 ディレクトリ名と対象ソースの対応の是正

決定者: Tetsuo Honda  
最終更新日: 2026-12-06

### 背景と課題

LADR-001 の範囲は、名前の文字の形 (`_`、ハイフン、先頭の大文字、末尾の `Test`) と、1 ファイルに 1 スイートの規則でした。`override-sample` のテストの調査で、テスト ディレクトリ名が対象ソースのファイル名と対応しないテストと、`TEST_SRCS` の本数やソースとディレクトリの対応が規範に合わないテストがほかにもあると分かり、この案件でどこまで直すかを決める必要がありました。

### 得られた事実

- `framework/testfw/docs/how-to-test.md` の「テストの構成単位」は、ソース 1 本につきテスト ディレクトリ 1 つ、ディレクトリ名は対象ソースのファイル名を lowerCamelCase 化して `Test` を付けた名前、`TEST_SRCS` は対象ソース 1 本、ファイルが 1 本の場合はディレクトリ名と同じ名前のファイル、統合テストは `TEST_SRCS` を宣言しない、と定めています。
- 質問の時点の走査 (2026-12-06、ルート b22771a6) と、回答の後の再走査 (2026-12-06、ルート 176bec13、porter 8f2cfde、cplat 79ea83bb) の結果は同じです。`app/*/test/src/` の `.cc` を含むディレクトリの `makepart.mk` と `makelocal.mk` から `TEST_SRCS` を読み、ディレクトリ名と比べました。
    - `TEST_SRCS` が 1 本で、ディレクトリ名がソースのファイル名と対応しない: 35 ディレクトリ (struct-meta 13、porter 7、cplat 6、calc 4、string-catalog-sample 2、cjson 1、openssl 1、zlib 1)。LADR-001 で改名するもの、`override-sample` の 2 つ、`subfolder-sample` の 3 つを除きます。
    - `TEST_SRCS` が 2 本以上: 28 ディレクトリ (cplat 18、porter 2、string-catalog-sample 2、cjson、lua、sqlite、zlib、service-sample、struct-meta が 1 ずつ)。
    - 1 本のソースを複数のディレクトリが `TEST_SRCS` に指定: 12 本 (cplat 5、porter 5、string-catalog-sample 1、struct-meta 1)。
- 35 ディレクトリのうち 25 は、ファイルが 1 本 (cplat の `traceTest/` だけは複数) で、対象ソースが 1 本、OS の接尾辞や大文字の続く語を含まず、ほかのディレクトリと対象ソースが重ならないため、規範から新しい名前が一意に決まります。
- `ADD_SRCS` は override ヘッダーによる関数の置換とカバレッジの集計の対象になりません (`framework/makefw/docs/makeparts.md` の「TEST_SRCS と ADD_SRCS の選択基準」)。
- cplat の OS ごとのソースは、ファイル全体を `#if defined(PLATFORM_LINUX)` または `#if defined(PLATFORM_WINDOWS)` で囲んでいます。
- 実行ファイル名はテスト ディレクトリ名から決まりますが、同じ app の別の親ディレクトリに同じ名前のテスト ディレクトリがある例が、すでにあります (calc の `cmd/addTest/` と `libcalcbaseTest/addTest/`)。

### 決定

3 種類の不適合 (ディレクトリ名と対象ソースの不対応、`TEST_SRCS` が 2 本以上、1 本のソースを複数のディレクトリが対象にする) を、すべてこの案件で直します。

規範から新しい名前が一意に決まる 25 ディレクトリは、規則どおりの名前に改名します。ファイルが 1 本のディレクトリは、ファイル名とスイート名、およびスイート名を含むサブ手順の名前も、新しいディレクトリ名に合わせます。

規範から形が一意に決まらない次の種類は、検討用 Markdown の追加の確認項目で確定します。

- 複数のファイルを持つディレクトリの改名でのファイル名 (Q-024)
- OS ごとに分けたソースのテスト (Q-025)
- 主たる対象が名前から決まるディレクトリの残りのソース (Q-026)
- 主たる対象が名前から決まらないディレクトリ (Q-027)
- カバレッジ以外の目的で `TEST_SRCS` を使うテスト (Q-028)
- 同じソースを対象にし、リンクの構成が異なるディレクトリ (Q-029)
- 大文字の続くソース名の変換 (Q-030)
- `TEST_SRCS` を持たず `integration/` の外にあるテストを範囲に含めるか (Q-031)
- ディレクトリの統合、`TEST_SRCS` の変更、テストの移動のコミットの分け方 (Q-032)
- 書き込み先に加わるサブモジュールと、案件 261205-test-tag-placement の順序 (Q-033)

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-06 13:07 | [Q-022](261205-porter-test-diagnostics-discussion.md#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) | C: 3 種類の不適合を、すべてこの案件で直す (推奨は A: この案件では直さず残課題一覧へ記録する) | なし | 新規に決定 (規範から一意に決まる 25 ディレクトリの改名を確定し、一意に決まらない種類を追加の Q-024 から Q-033 で確認) |
