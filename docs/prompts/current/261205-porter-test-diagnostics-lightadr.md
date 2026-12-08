<!--
生成元: agree-before-implement スキル
文書種別: 簡易 ADR (lightadr)
最終更新日時: 2026-12-08 05:45:37 JST
最終更新エージェント: claude code (Opus 5.5) / セッション ID: session_01KJc53QX58Mr98Ysb42caFt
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
| [LADR-008](#ladr-008-改名と分割のコミットの分け方) | 改名と分割のコミットの分け方 | 2026-12-06 | [Q-019](261205-porter-test-diagnostics-discussion.md#q-019-改名と分割のコミットの分け方)、[Q-032](261205-porter-test-diagnostics-discussion.md#q-032-再構成のコミットの分け方) |
| [LADR-009](#ladr-009-ディレクトリ名と対象ソースの対応の是正) | ディレクトリ名と対象ソースの対応の是正 | 2026-12-06 | [Q-022](261205-porter-test-diagnostics-discussion.md#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) |
| [LADR-010](#ladr-010-改名や移動をするディレクトリのファイル名) | 改名や移動をするディレクトリのファイル名 | 2026-12-06 | [Q-024](261205-porter-test-diagnostics-discussion.md#q-024-複数のファイルを持つディレクトリの改名でのファイル名)、[Q-037](261205-porter-test-diagnostics-discussion.md#q-037-ファイル名の接頭辞の規則の規範への明記)、[Q-038](261205-porter-test-diagnostics-discussion.md#q-038-移し先のファイルと名前が重なる場合のファイル名) |
| [LADR-011](#ladr-011-os-ごとに分けたソースのテスト) | OS ごとに分けたソースのテスト | 2026-12-06 | [Q-025](261205-porter-test-diagnostics-discussion.md#q-025-os-ごとに分けたソースのテストの名前と形)、[Q-039](261205-porter-test-diagnostics-discussion.md#q-039-os-の接尾辞を含む名前の既存のディレクトリの扱い) |
| [LADR-012](#ladr-012-主たる対象が名前から決まるディレクトリの残りのソース) | 主たる対象が名前から決まるディレクトリの残りのソース | 2026-12-06 | [Q-026](261205-porter-test-diagnostics-discussion.md#q-026-主たる対象が名前から決まるディレクトリの残りのソース) |
| [LADR-013](#ladr-013-主たる対象が名前から決まらないディレクトリ) | 主たる対象が名前から決まらないディレクトリ | 2026-12-06 | [Q-027](261205-porter-test-diagnostics-discussion.md#q-027-主たる対象が名前から決まらないディレクトリの扱い) |
| [LADR-014](#ladr-014-カバレッジ以外の目的で-test_srcs-を使うテスト) | カバレッジ以外の目的で TEST_SRCS を使うテスト | 2026-12-06 | [Q-028](261205-porter-test-diagnostics-discussion.md#q-028-カバレッジ以外の目的で-test_srcs-を使うテスト) |
| [LADR-015](#ladr-015-同じソースを対象にしリンクの構成が異なるディレクトリ) | 同じソースを対象にしリンクの構成が異なるディレクトリ | 2026-12-06 | [Q-029](261205-porter-test-diagnostics-discussion.md#q-029-同じソースを対象にしリンクの構成が異なるディレクトリ) |
| [LADR-016](#ladr-016-大文字の続くソース名のテストの名前) | 大文字の続くソース名のテストの名前 | 2026-12-06 | [Q-030](261205-porter-test-diagnostics-discussion.md#q-030-大文字の続くソース名の-lowercamelcase-化)、[Q-036](261205-porter-test-diagnostics-discussion.md#q-036-cjson-の-cjsontestcc-の扱い) |
| [LADR-017](#ladr-017-test_srcs-を持たない-integration-の外のテスト) | TEST_SRCS を持たない integration の外のテスト | 2026-12-06 | [Q-031](261205-porter-test-diagnostics-discussion.md#q-031-test_srcs-を持たない-integration-の外のテスト)、[Q-034](261205-porter-test-diagnostics-discussion.md#q-034-test_srcs-を持たないテストの残りの扱い)、[Q-035](261205-porter-test-diagnostics-discussion.md#q-035-integration-へ移すテストの名前) |
| [LADR-018](#ladr-018-追加のサブモジュールとタグの移動の案件の順序) | 追加のサブモジュールとタグの移動の案件の順序 | 2026-12-06 | [Q-033](261205-porter-test-diagnostics-discussion.md#q-033-追加のサブモジュールとタグの移動の案件の順序) |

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
最終更新日: 2026-12-08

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

特定した原因 (双方向の通信種別で、自端が CONNECTED になっても相手側がまだ DATA を受け付けず、最初の送信が破棄される) は、ライブラリで直します。この案件ではライブラリも p7 も変更せず、別の案件として残課題一覧に優先度を高として記録し、次の案件で最優先に検討します。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-05 09:05 | [Q-005](261205-porter-test-diagnostics-discussion.md#q-005-p7-の失敗への対処の範囲) | A: 失敗のメッセージを分離し、連続実行で原因を調べる | なし | 新規に決定 |
| 2026-12-06 11:18 | [Q-014](261205-porter-test-diagnostics-discussion.md#q-014-p7-の反復の回数) | C: 並びごとに 50 回 (環境ごとに 250 回) (推奨はなし) | なし | 決定を補足 (反復の回数) |
| 2026-12-06 11:18 | [Q-015](261205-porter-test-diagnostics-discussion.md#q-015-p7-の反復で使うオプション) | A: `--cond` と `--port` だけを指定し、ほかは既定値にする (推奨) | なし | 決定を補足 (反復で使うオプション) |
| 2026-12-08 05:35 | [Q-041](261205-porter-test-diagnostics-discussion.md#q-041-p7-の登録の破棄への対処の範囲) | C: ライブラリを直す (別の案件として起こし、この案件では残課題に記録する) (推奨は B) | 自端の CONNECTED になる条件に不足があるととらえることができる。優先度高で次回の優先検討事項とすべきだろう。 | 決定を補足 (特定した原因の修正の範囲) |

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
- 改名は `TEST_SRCS` を変えず、テストの結果も変わりません。ディレクトリの統合、`TEST_SRCS` から `ADD_SRCS` への移動、ディレクトリの新設、テストの別のディレクトリへの移動 (以下、再構成) は、`TEST_SRCS` とリンクの構成を変えるため、カバレッジの値とテストの通り方が変わることがあります (`framework/makefw/docs/makeparts.md` の「TEST_SRCS と ADD_SRCS の選択基準」)。

### 決定

リポジトリごとに、改名、分割、再構成の 3 つのコミットに分けます。該当する変更がないリポジトリでは、そのコミットを作りません。porter は、このほかに結合テストの診断と p7 の診断のコミットを作ります。

- 改名のコミットは、`TEST_SRCS` を変えない名前の変更と移動だけです。`override-sample` の結合の試験の `integration/` への移動 (LADR-001) と、`TEST_SRCS` を持たないテストの `integration/` への移動 (LADR-017) を含みます。
- 分割のコミットは、複数のスイートを持つファイルのスイートごとの分割 (LADR-007) です。
- 再構成のコミットは、ディレクトリの統合と新設、`TEST_SRCS` の変更、テストの移動です。
- コミットは、改名、分割、再構成の順に作ります。どのコミットの時点でも、ビルドとテストが通る状態にします。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-06 11:18 | [Q-019](261205-porter-test-diagnostics-discussion.md#q-019-改名と分割のコミットの分け方) | A: リポジトリごとに、改名のコミットと分割のコミットを分ける (推奨) | なし | 新規に決定 |
| 2026-12-06 13:40 | [Q-032](261205-porter-test-diagnostics-discussion.md#q-032-再構成のコミットの分け方) | A: リポジトリごとに、改名、分割、再構成の 3 つのコミットに分ける (推奨) | なし | 決定を補足 (再構成のコミットを追加し、3 つのコミットの内容と順序を確定) |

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

規範から形が一意に決まらない種類の扱いは、次の決定に記録します。

| 種類 | 決定 |
| --- | --- |
| 改名や移動をするディレクトリのファイル名 | LADR-010 |
| OS ごとに分けたソースのテスト | LADR-011 |
| 主たる対象が名前から決まるディレクトリの残りのソース | LADR-012 |
| 主たる対象が名前から決まらないディレクトリ | LADR-013 |
| カバレッジ以外の目的で `TEST_SRCS` を使うテスト | LADR-014 |
| 同じソースを対象にし、リンクの構成が異なるディレクトリ | LADR-015 |
| 大文字の続くソース名のテストの名前 | LADR-016 |
| `TEST_SRCS` を持たず `integration/` の外にあるテスト | LADR-017 |
| 再構成のコミットの分け方 | LADR-008 |
| 書き込み先に加わるサブモジュールと、案件 261205-test-tag-placement の順序 | LADR-018 |

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-06 13:07 | [Q-022](261205-porter-test-diagnostics-discussion.md#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) | C: 3 種類の不適合を、すべてこの案件で直す (推奨は A: この案件では直さず残課題一覧へ記録する) | なし | 新規に決定 (規範から一意に決まる 25 ディレクトリの改名を確定し、一意に決まらない種類を追加の Q-024 から Q-033 で確認) |
| 2026-12-06 13:40 | [Q-024](261205-porter-test-diagnostics-discussion.md#q-024-複数のファイルを持つディレクトリの改名でのファイル名) から [Q-033](261205-porter-test-diagnostics-discussion.md#q-033-追加のサブモジュールとタグの移動の案件の順序) | 種類ごとの回答 (LADR-008、LADR-010 から LADR-018 に記録) | なし | 決定を補足 (一意に決まらない種類の扱いを、種類ごとの決定へ振り分け) |
| 2026-12-07 21:20 | 実施の結果 (作業 4.5、4.8、4.11) | なし (ユーザーの判断を要しない記録) | なし | 決定は変えない。再構成のうち T-01、T-02、T-05、T-06、T-08、T-10、T-11、T-12、T-15、T-16、T-17、T-18、T-19 は、最終仕様の停止条件 (振り分けられないテスト、移し先と名前が重なるなど) に当たり実施していない。ユーザーの自走の指示により問い合わせず、残課題一覧の BL-001、BL-002、BL-003、BL-005 へ送った。第 3 ゲートで提示する |

## LADR-010 改名や移動をするディレクトリのファイル名

決定者: Tetsuo Honda  
最終更新日: 2026-12-06

### 背景と課題

規範は、ファイルが 1 本のディレクトリではファイル名をディレクトリ名と同じにすると定めていますが、ファイルが複数のディレクトリでは、ファイル名とディレクトリ名の関係を定めていません。テスト ファイルを複数持つディレクトリを改名する場合と、統合や移動でテスト ファイルを別の名前のディレクトリへ移す場合に、ファイル名とスイート名を変えるかどうかを決める必要がありました。

### 得られた事実

- `framework/testfw/docs/how-to-test.md` の「テスト ファイルとスイート名を一致させる」は、ファイル名とスイート名を一致させ、1 ファイルに 1 スイートとすること、テスト対象の関数ごとにファイルを分けられることを定めています。例は `sampleNameTest/` の中の `sampleFooTest.cc` と `sampleBarTest.cc` です。
- 改名するディレクトリのうち、テスト ファイルが複数あるのは、cplat の `trace/traceTest/` (R-27。`traceTest.cc`、`traceAllocFailureTest.cc`、`traceCoverageTest.cc`、`traceHookTest.cc`、`traceShutdownTest.cc`)、`trace/trace_fileTest/` (R-07。ほかの 2 本は `traceFile` で始まる)、`trace/trace_syslogTest/` (R-08。`syslogFailureInjectionTest.cc`) です (2026-12-06、cplat 581c0bbf)。
- cjson の `cmd/cjsonTest/` には、`cjsonTest.cc` (スイート `cjsonTest`、3 件) と `cjsonJsoncTest.cc` (スイート `cjsonJsoncTest`、9 件) があります。`cjsonTest.cc` の 3 件は、`cJSON.c` と `cJSON_Utils.c` (`ADD_SRCS`) の関数 (`cjson_app_cJSON_Parse()`、`cjson_app_cJSONUtils_MergePatch()` など) を呼び出し、対象ソースの `cJSON_JSONC.c` を試験していません (2026-12-06、cjson 9a2d518)。
- `traceTest/` のサブ手順の名前は、5 つのスイート名を含みます (定義 9 か所、参照 186 か所)。
- 改名しないディレクトリで、ディレクトリ名の語幹で始まらないテスト ファイルは、cplat の 11 ディレクトリの 29 本と、porter の `integration/porterSendRecvTest/` の 5 本です (2026-12-06、`TEST` 系のマクロを含む `.cc` の走査)。規則を当てはめると、cplat の `crt/sysStatTest/statTimestampTest.cc` は `sysStatStatTimestampTest.cc` に、分割 S-18 で生じる `etwSessionSubscribeIntegrationTest.cc` は `etwSessionIntegrationSubscribeIntegrationTest.cc` になり、同じ語が重なります。

### 決定

テスト ファイルを複数持つディレクトリを改名する場合と、統合や移動でテスト ファイルを別の名前のディレクトリへ移す場合は、そのディレクトリのすべてのテスト ファイルの名前とスイート名を、新しいディレクトリ名の語幹 (末尾の `Test` を除いた部分) で始まる名前にします。スイート名を含むサブ手順の名前も合わせて変えます。

- すでに新しい語幹で始まるファイルは、名前を変えません (例: `traceFileAllocFailureTest.cc`)。
- 新しい語幹で始まらないファイルは、ファイル名の先頭のうち元のディレクトリ名と共通する語を、新しい語幹に置き換えます (例: `traceAllocFailureTest.cc` は `tracerAllocFailureTest.cc`、`syslogFailureInjectionTest.cc` は `traceSyslogFailureInjectionTest.cc`)。
- ディレクトリ名と共通する語がないファイルは、語幹を前に付けます (例: `allocTest.cc` は `stdlibAllocTest.cc`)。
- 置き換えると、移し先のほかのファイルと名前が重なる場合は、元のディレクトリ名のうち、移し先の対象を表す語以外の語を残し、別のファイルにします (例: `porterTestOutputTracerTest.cc` は `porter-testTracerTest.cc`、`structMetaIndexFailureTest.cc` は `indexFailureTest.cc`、`packetEmissionTest.cc` から `potrSendThreadTest/` へ移すテストは `potrSendThreadPacketEmissionTest.cc`)。残す語がない場合は、作業を止めて確認項目を追加します。
- この扱いを `how-to-test.md` の「テスト ファイルとスイート名を一致させる」の節に明記し、例を `sampleNameTest/sampleNameFooTest.cc`、`sampleNameBarTest.cc` に改めます。改名しないディレクトリの 34 本 (cplat 11 ディレクトリの 29 本、porter の `integration/porterSendRecvTest/` の 5 本。分割 S-13 と S-18 で生じる 3 本を含む) も、この案件で直します。
- 語幹を付けた名前で、語幹と残りの部分に同じ語が重なる場合 (`sysStatStatTimestampTest.cc`、`etwSessionIntegrationSubscribeIntegrationTest.cc`) 場合は、残りの部分から語幹に含まれる語を除きます ([Q-040](261205-porter-test-diagnostics-discussion.md#q-040-語幹を付けた名前で同じ語が重なる場合のファイル名) の回答 B。`sysStatTimestampTest.cc`、`etwSessionIntegrationSubscribeTest.cc`)。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-06 13:40 | [Q-024](261205-porter-test-diagnostics-discussion.md#q-024-複数のファイルを持つディレクトリの改名でのファイル名) | C: すべてのファイルの接頭辞を、新しいディレクトリ名に合わせる (推奨は A: ファイル名とスイート名を変えず、ディレクトリだけを改名する) | なし | 新規に決定 (名前が重なる場合、cjson の扱い、規範への明記は追加の Q-036 から Q-038 で確認) |
| 2026-12-06 15:20 | [Q-037](261205-porter-test-diagnostics-discussion.md#q-037-ファイル名の接頭辞の規則の規範への明記) | B: 規範に明記して例を改め、改名しないディレクトリの 34 本もこの案件で直す (推奨) | なし | 決定を拡張 (規範への明記と、すべてのディレクトリへの適用。同じ語が重なる場合は追加の Q-040 で確認) |
| 2026-12-06 14:43 | [Q-040](261205-porter-test-diagnostics-discussion.md#q-040-語幹を付けた名前で同じ語が重なる場合のファイル名) | B: 残りの部分から、語幹に含まれる語を除く (推奨) | なし | LADR-010 に補足 |
| 2026-12-06 15:20 | [Q-038](261205-porter-test-diagnostics-discussion.md#q-038-移し先のファイルと名前が重なる場合のファイル名) | A: 元のディレクトリ名のうち、移し先の対象を表す語以外の語を残し、別のファイルにする (推奨) | なし | 決定を補足 (名前が重なる場合の規則) |

## LADR-011 OS ごとに分けたソースのテスト

決定者: Tetsuo Honda  
最終更新日: 2026-12-06

### 背景と課題

規範は、ディレクトリ名を対象ソースのファイル名から導き、`TEST_SRCS` に対象ソースを 1 本だけ指定すると定めています。OS ごとに分けたソース (`socket_linux.c` と `socket_windows.c` など) を対象にするテストの名前と形を決める必要がありました。

### 得られた事実

- cplat の OS ごとのソースは、ファイル全体を `#if defined(PLATFORM_LINUX)` または `#if defined(PLATFORM_WINDOWS)` で囲んでいます。1 回のビルドで中身がコンパイルされるのは、組のうち 1 本だけです。
- 該当は cplat の 10 ディレクトリです (`runtime/processPriorityTest/`、`crypto/cryptoTest/`、`crypto/randomTest/`、`mmap/mmapTest/`、`sync/syncTest/`、`net/socketTest/`、`net/endpointTest/`、`runtime/stackLimitTest/`、`crt/tempDirTest/`、`crt/tempFileTest/`)。
- `net/socketTest/` は、`socket_linux.c`、`socket_windows.c`、`socket_watch_linux.c`、`socket_watch_windows.c` の 4 本を `TEST_SRCS` に持ち、`socketTest.cc` (7600 行、86 件) の 1 本です。テスト関数名が `watch_` で始まるテストは 30 件です (2026-12-06、cplat 581c0bbf)。
- OS ごとのソースを別々のディレクトリで試験し、ディレクトリ名に接尾辞を含めている既存のディレクトリが 16 あります。うち 14 は組の両方を試験し、cplat の `account/accountLsaWindowsTest/` (`account_lsa_windows.c`) と process-orchestration-sample の `ipcTransportPipeWindowsTest/` (`ipc_transport_pipe_windows.c`) は、組の片方しかないソースのテストです。同じ形の cplat の `runtime/stackLimitTest/`、`crt/tempDirTest/`、`crt/tempFileTest/` は、接尾辞を除いた名前です。

### 決定

`framework/testfw/docs/how-to-test.md` に、OS の接尾辞 (`_linux`、`_windows`) を除いた名前をディレクトリ名とし、同じ語幹の OS ごとのソース (と共通のソース) を 1 つのディレクトリの `TEST_SRCS` に並べる規則を加えます。

- cplat の `net/socketTest/` を、`socketTest/` (`socket_linux.c`、`socket_windows.c`) と `socketWatchTest/` (`socket_watch_linux.c`、`socket_watch_windows.c`。新設) に分け、`socket_watch_*.c` を主に試験するテストを `socketWatchTest/` へ移します。
- ほかの 9 ディレクトリは、規則に合うため、名前と形を変えません。
- cplat の `clock/localTimeTest/` の `clock_local_rules_linux.c` と `clock_local_rules_windows.c` は、この規則で `clock/clockLocalRulesTest/` にまとめます (LADR-012)。
- 組を OS ごとに別々のディレクトリで試験する形も、規則の中で認めます。その場合に限り、ディレクトリ名に OS の接尾辞を含めます。該当する既存の 14 ディレクトリ (cplat の `account/accountLinuxTest/` と `accountWindowsTest/`、`accountTokenLinuxTest/` と `accountTokenWindowsTest/`、`prompt/promptLinuxTest/` と `promptWindowsTest/`、`service/serviceLinuxTest/` と `serviceWindowsTest/`、`session/sessionLinuxTest/` と `sessionWindowsTest/`、porter の `cmd/linux/tcpServerLinuxTest/` と `cmd/windows/tcpServerWindowsTest/`、process-orchestration-sample の `ipcTransportUnixLinuxTest/` と `ipcTransportUnixWindowsTest/`) は変えません。
- 組の片方しかないソースのテストは、接尾辞を除いた名前にそろえます。cplat の `account/accountLsaWindowsTest/` を `account/accountLsaTest/` に、process-orchestration-sample の `ipcTransportPipeWindowsTest/` を `ipcTransportPipeTest/` に改名し、中のファイル名とスイート名も LADR-010 の規則で改めます。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-06 13:40 | [Q-025](261205-porter-test-diagnostics-discussion.md#q-025-os-ごとに分けたソースのテストの名前と形) | A: OS の接尾辞を除いた名前をディレクトリ名とし、同じ語幹の OS ごとのソースを 1 つのディレクトリの `TEST_SRCS` に並べる規則を加える。`socketTest` は `socketTest` と `socketWatchTest` に分ける (推奨) | なし | 新規に決定 (接尾辞を含む名前の既存のディレクトリとの関係は追加の Q-039 で確認) |
| 2026-12-06 15:20 | [Q-039](261205-porter-test-diagnostics-discussion.md#q-039-os-の接尾辞を含む名前の既存のディレクトリの扱い) | B: 別々のディレクトリで試験する形を規則の中で認め、片方しかないソースは接尾辞を除いた名前にそろえる (2 ディレクトリを改名) (推奨) | なし | 決定を補足 |

## LADR-012 主たる対象が名前から決まるディレクトリの残りのソース

決定者: Tetsuo Honda  
最終更新日: 2026-12-06

### 背景と課題

`TEST_SRCS` が 2 本以上で、そのうち 1 本がディレクトリ名に対応するテストについて、残りのソースの扱いを決める必要がありました。

### 得られた事実

- `ADD_SRCS` は、override ヘッダーによる関数の置換とカバレッジの集計の対象になりません (`framework/makefw/docs/makeparts.md` の「TEST_SRCS と ADD_SRCS の選択基準」)。
- 該当は 9 ディレクトリです。残りのソースのうち、そのソースを `TEST_SRCS` に持つ別のディレクトリがあるのは 5 本 (`calendar.c`、`utc_time.c`、`timespan.c`、`sys_stat_format.c`、`sym_loader_dispose.c`)、ないのは 7 本 (`clock_local_rules_linux.c`、`clock_local_rules_windows.c`、`ui_language_tag.c`、`service_linux_events.c`、`service-sample-impl.c`、`gen/sample_metrics.c`、`gen/sample_trace.c`) です。
- cplat の `service/serviceLinuxTest/` は、`service_linux_events.inject.c` で `service_linux_events.c` の内部を操作しています (2026-12-06、cplat 581c0bbf)。

### 決定

残りのソースを `TEST_SRCS` から外し、`TEST_SRCS` を主たる対象の 1 本にします。

- 自分のディレクトリがあるソースは、`ADD_SRCS` へ移します。
- 自分のディレクトリがないソースは、ディレクトリを新設し、そのソースを主に試験するテストを移します。新設するのは、cplat の `clock/clockLocalRulesTest/`、`locale/uiLanguageTagTest/`、`service/serviceLinuxEventsTest/`、service-sample の `cmd/service-sample-implTest/`、string-catalog-sample の `cmd/sampleMetricsTest/` と `cmd/sampleTraceTest/` です。
- `ADD_SRCS` へ移したことで失敗するテストは、そのソースのディレクトリへ移します。
- 新設するディレクトリへ移すテストが見つからない場合は、作業を止めて扱いを確認項目として追加します。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-06 13:40 | [Q-026](261205-porter-test-diagnostics-discussion.md#q-026-主たる対象が名前から決まるディレクトリの残りのソース) | A: 残りのソースを `TEST_SRCS` から外す。自分のディレクトリがあるソースは `ADD_SRCS` へ移し、ないソースはディレクトリを新設してテストを移す (推奨) | なし | 新規に決定 |

## LADR-013 主たる対象が名前から決まらないディレクトリ

決定者: Tetsuo Honda  
最終更新日: 2026-12-06

### 背景と課題

`TEST_SRCS` が 2 本以上で、どのソースもディレクトリ名に対応しない 8 ディレクトリは、残すソースを規則から決められません。どの形で規則に合わせるかを決める必要がありました。

### 得られた事実

- 該当は、cplat の `hashtable/hashtableTest/` (ソース 8 本、17 ファイル、175 件)、`string_catalog/stringCatalogFilterSlotTest/` (ソース 3 本)、`string_catalog/stringCatalogFilterImageTest/` (ソース 2 本)、`benchIoFailureTest/` (ソース 2 本)、porter の `libporter/packetEmissionTest/` (ソース 5 本。うち 4 本は自分のディレクトリでも `TEST_SRCS`。4 本の `.inject.c` を使う)、string-catalog-sample の `cmd/sampleFilterTest/` (ソース 6 本)、`cmd/sampleFilterShareClockTest/` (`sample_filter_share_region.c`。`sampleFilterTest` と重複)、struct-meta の `structMetaAccessTest/` (ソース 2 本) です。
- 規範は、ソース 1 本ごとに `static` 関数を含む全分岐へ到達する設計を定めています (`how-to-test.md` の「テストの構成単位」)。

### 決定

ソースごとにディレクトリを分け、各テストを、主に試験するソースのディレクトリへ振り分けます。規範に規則は加えません。

- 振り分けは、着手の時点で、各テストが主に到達させる対象ソースの分岐から決めます。複数のソースの `static` 関数を同時に使うなど、振り分けられないテストが見つかった場合は、作業を止めて扱いを確認項目として追加します。
- 移したファイルの名前は LADR-010 に従います。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-06 13:40 | [Q-027](261205-porter-test-diagnostics-discussion.md#q-027-主たる対象が名前から決まらないディレクトリの扱い) | A: ソースごとにディレクトリを分け、テストを主に試験するソースのディレクトリへ振り分ける (推奨) | なし | 新規に決定 |

## LADR-014 カバレッジ以外の目的で TEST_SRCS を使うテスト

決定者: Tetsuo Honda  
最終更新日: 2026-12-06

### 背景と課題

製品ソースのカバレッジではなく、override ヘッダーによる関数の置換を効かせるために `TEST_SRCS` を使っているテストの扱いを決める必要がありました。

### 得られた事実

- `TEST_SRCS` だけが override ヘッダーによる置換の対象になり、`ADD_SRCS` とテスト ディレクトリ直下のソースは対象になりません (`framework/makefw/docs/makeparts.md`)。
- 該当は 6 ディレクトリです。mock ライブラリの試験の 5 つ (cjson の `libcjsonTest/mockCjsonTest/`、lua の `libluaTest/mockLuaTest/`、sqlite の `libsqlite3Test/mockSqlite3Test/`、zlib の `libzlibTest/mockZlibTest/`、openssl の `mockOpensslTest/`) は、テスト ディレクトリの補助ソースを `TEST_SRCS` に指定します。porter の `integration/porterCancelFailureTest/` は、OS の mock を cplat のソケットの実装に効かせるため、cplat のソケットの 4 本を `TEST_SRCS` に指定します。

### 決定

`framework/testfw/docs/how-to-test.md` に、override ヘッダーによる置換を効かせるために、製品ソースのカバレッジ以外の目的で `TEST_SRCS` を使う場合 (mock ライブラリの試験の補助ソース、統合テストでの OS の mock の注入) は、理由を `makepart.mk` に書いたうえで認める例外を加えます。mock ライブラリの試験のディレクトリ名は「mock ライブラリ名 + `Test`」とします。6 つのディレクトリの名前と形は変えません。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-06 13:40 | [Q-028](261205-porter-test-diagnostics-discussion.md#q-028-カバレッジ以外の目的で-test_srcs-を使うテスト) | A: 規範に例外を加え、6 つのディレクトリの名前と形を変えない (推奨) | なし | 新規に決定 |

## LADR-015 同じソースを対象にしリンクの構成が異なるディレクトリ

決定者: Tetsuo Honda  
最終更新日: 2026-12-06

### 背景と課題

同じソースを `TEST_SRCS` に持ち、リンクするライブラリが異なる 2 つのテスト ディレクトリの組が 2 つあり、そのままでは 1 つのディレクトリに入れられません。扱いを決める必要がありました。

### 得られた事実

- porter の `prod/src/cmd/porter-test/porter-test.c` は、`cmd/porterTestOutputTest/` (24 件。実ライブラリの `porter`、`mock_cplat`、`mock_libc`) と `cmd/porterTestOutputTracerTest/` (1 件。`mock_porter`、`mock_cplat`、`mock_libc`) が対象にしています。
- struct-meta の `prod/libsrc/struct_meta/meta/index.c` は、`structMetaIndexTest/` (9 件。実ライブラリの `cplat`、`mock_libc`) と `structMetaIndexFailureTest/` (5 件。`mock_cplat`、`mock_libc`) が対象にしています。
- `mock_cplat` は既定で実際の libcplat へ処理を委ねます。`mock_porter` は実際の porter へ委ねず、既定では固定の値を返します。
- 4 つのディレクトリは、それぞれ `porter-test.inject.c` または `index.inject.c` を持ちます (2026-12-06)。

### 決定

2 組とも 1 つのディレクトリに統合し、リンクの構成を mock の側にそろえます。

- porter は `cmd/porter-testTest/` (`LIBS += mock_porter mock_cplat mock_libc`) にします。`porterTestOutputTest` の 24 件のうち実際の porter の動作に頼る箇所を、`mock_porter` の期待値に書き換えます。
- struct-meta は `indexTest/` (`LIBS += mock_cplat mock_libc`) にします。
- 2 つの `.inject.c` と `.inject.h` は、統合先で 1 組にまとめます。
- 統合先のファイル名は LADR-010 に従います。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-06 13:40 | [Q-029](261205-porter-test-diagnostics-discussion.md#q-029-同じソースを対象にしリンクの構成が異なるディレクトリ) | A: 2 本とも統合し、リンクの構成を mock の側にそろえる (`porter-test.c` はテストの書き換えを含む) (推奨) | なし | 新規に決定 |

## LADR-016 大文字の続くソース名のテストの名前

決定者: Tetsuo Honda  
最終更新日: 2026-12-06

### 背景と課題

規範は「対象ソースのファイル名を lowerCamelCase 化」と定めていますが、`JSON` のような大文字の続く語の変換を定めていません。cjson の `cJSON_JSONC.c` のテスト ディレクトリ名を決める必要がありました。

### 得られた事実

- 該当は cjson の `test/src/cmd/cjsonTest/` の 1 ディレクトリだけです。`TEST_SRCS` は `prod/libsrc/cjson/jsonc/cJSON_JSONC.c` です。
- 同じディレクトリのファイル名とスイート名は、すでに `cjsonJsoncTest` の形です。
- 同じディレクトリの `cjsonTest.cc` (スイート `cjsonTest`、3 件) は、`cJSON.c` と `cJSON_Utils.c` (`ADD_SRCS`) の関数を呼び出し、`cJSON_JSONC.c` を試験していません。呼び出す関数は、ビルド済みの `cjson_app` ライブラリの公開ヘッダーにあります (2026-12-06、cjson 9a2d518)。

### 決定

`cJSON_JSONC.c` のテスト ディレクトリ名は、語ごとに先頭だけを大文字にし、ほかを小文字にした `cmd/cjsonJsoncTest/` にします。変換の規則は、該当が 1 つだけのため、`how-to-test.md` に加えません。

`cmd/cjsonTest/` の `cjsonJsoncTest.cc` (9 件) を、新設の `cmd/cjsonJsoncTest/` へ移し、`TEST_SRCS` と `ADD_SRCS` といまの設定を引き継ぎます。JSONC を試験していない `cjsonTest.cc` (3 件) は、ビルド済みライブラリの動作確認として `cmd/cjsonTest/` に残し、`TEST_SRCS` と `ADD_SRCS` を持たない `LIBS += cjson_app` の構成にします。このディレクトリは、LADR-017 の種類 1 として `integration/cjsonIntegrationTest/` へ移します。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-06 13:40 | [Q-030](261205-porter-test-diagnostics-discussion.md#q-030-大文字の続くソース名の-lowercamelcase-化) | A: `cjsonJsoncTest/` にする (推奨) | なし | 新規に決定 |
| 2026-12-06 15:20 | [Q-036](261205-porter-test-diagnostics-discussion.md#q-036-cjson-の-cjsontestcc-の扱い) | A: `cjsonTest.cc` をビルド済みライブラリの動作確認として `cmd/cjsonTest/` に残し、JSONC の試験を `cmd/cjsonJsoncTest/` へ移す (推奨) | なし | 決定を補足 |

## LADR-017 TEST_SRCS を持たない integration の外のテスト

決定者: Tetsuo Honda  
最終更新日: 2026-12-06

### 背景と課題

規範は「`TEST_SRCS` を空にしない」(例外はライブラリ全体を対象とする検査で、理由を `makepart.mk` に書く) と「統合テストは `TEST_SRCS` を宣言しない」を定めています。`TEST_SRCS` を持たず、`test/src/integration/` の外に置かれているテストを、この案件の範囲に含めるかを決める必要がありました。

### 得られた事実

走査で見つかったのは次の 11 ディレクトリです (公開シンボル表の照合の `exportTest` は、規範の例外に当たるため除く)。内容は、2026-12-06 の作業ツリー (ルート 2787f2af、cplat 581c0bbf、cjson 9a2d518、zlib 582690d、lua cd84249、sqlite b940ac4) の `makepart.mk` とテストで確かめました。

| app | ディレクトリ | 試験の内容 | リンク |
| --- | --- | --- | --- |
| cjson | `cmd/cjsonJsoncDynamicLoadTest/` | 動的ライブラリ `libcjson_app` を `dlopen` などで読み込んだ後の、スレッド局所の状態の確認 (1 件) | `dl` (Linux) |
| cjson | `cmd/cjsonIntegerTest/` | ビルド済みの `cjson_app` の整数拡張 API の動作確認 (12 件) | `cjson_app` |
| lua | `cmd/luaTest/` | ビルド済みの `lua_app` の API の動作確認 (3 件) | `lua_app` |
| sqlite | `cmd/sqliteTest/` | ビルド済みの `sqlite3_app` の API の動作確認 (3 件) | `sqlite3_app` |
| zlib | `cmd/zlibTest/` | ビルド済みの `zlib_app` の API の動作確認 (8 件)。`makepart.mk` に理由のコメントがない | `zlib_app` |
| cplat | `libcplatTest/errorContractTest/` | `detail_out` を持つ公開 API 全件の契約の横断的な検査 (4 件) | `cplat` |
| cplat | `libcplatTest/base/platformFeatureTest/` | `<cplat/base/platform.h>` の取り込みと `_GNU_SOURCE` の検査 (1 件)。テスト ディレクトリの `platformFeatureProbe.c` を使う | なし |
| cplat | `libcplatTest/sync/atomicTest/` | `static inline` 関数だけで構成される `atomic.h` の契約の検査 (8 ファイル、46 件) | `cplat` |
| cplat | `libcplatTest/crt/parseMockTest/` | `mock_cplat` の整数の解析の関数が実際の libcplat へ委ねることの検査 (4 件) | `mock_cplat` |
| struct-meta | `structMetaCatalogTest/` | 実行時にヘッダーを解析する経路の、公開 API の端から端までの確認 (6 件) | `cplat`、`struct_meta` |
| process-orchestration-sample | `libprocess_orchestrationTest/ipcUnitTest/` | IPC のクライアント、サーバー、転送路を実際のライブラリで動かす試験 (16 件)。`makepart.mk` がなく、app の `test/makepart.mk` の `LIBS += process_orchestration cplat` でリンクする | `process_orchestration`、`cplat` |

### 決定

11 ディレクトリを、この案件の範囲に含めます。

- 複数のコンポーネントを実際に動かす試験は、`test/src/integration/` へ移します。該当は、struct-meta の `structMetaCatalogTest/` (`struct_meta` と `cplat`) と、process-orchestration-sample の `ipcUnitTest/` (`process_orchestration` と `cplat`) の 2 つです。
- ビルド済みライブラリの動作確認 (種類 1) も、`test/src/integration/` へ移します。該当は、cjson の `cmd/cjsonJsoncDynamicLoadTest/`、`cmd/cjsonIntegerTest/`、`cmd/cjsonTest/` (LADR-016 の後)、lua の `cmd/luaTest/`、sqlite の `cmd/sqliteTest/`、zlib の `cmd/zlibTest/` です。`integration/` を持たない app には `integration/makefile` を新設し、空になる lua と sqlite の `cmd/` は削除します。
- `integration/` へ移すテストの名前は、末尾を `IntegrationTest` にそろえます (`structMetaCatalogIntegrationTest`、`ipcIntegrationTest`、`cjsonJsoncDynamicLoadIntegrationTest`、`cjsonIntegerIntegrationTest`、`cjsonIntegrationTest`、`luaIntegrationTest`、`sqliteIntegrationTest`、`zlibIntegrationTest`)。ファイル名とスイート名は LADR-010 の規則に従います。
- `how-to-test.md` の「TEST_SRCS を空にしない」の例外は、ライブラリ全体を対象とする検査と、ヘッダーだけで実装された対象の検査の 2 つにします。ヘッダーだけの検査 (種類 2) のディレクトリ名は、ヘッダーのファイル名から導きます。cplat の `base/platformFeatureTest/` を `base/platformTest/` に改名し、`sync/atomicTest/` は変えません。
- mock の委譲の検査 (種類 3) の cplat の `crt/parseMockTest/` は削除します。
- 公開 API 全件の契約の検査 (種類 4) の cplat の `errorContractTest/` は、ライブラリ全体を対象とする検査として変えません。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-06 13:40 | [Q-031](261205-porter-test-diagnostics-discussion.md#q-031-test_srcs-を持たない-integration-の外のテスト) | B: 範囲に含め、結合の試験は `integration/` へ移す。残りの扱いは追加の確認項目で決める (推奨は A: この案件の範囲外とし、残課題一覧に記録する) | なし | 新規に決定 (移した後の名前を Q-035、残りの扱いを Q-034 で確認) |
| 2026-12-06 15:20 | [Q-034](261205-porter-test-diagnostics-discussion.md#q-034-test_srcs-を持たないテストの残りの扱い) | B: 例外を「ライブラリ全体の検査」と「ヘッダーだけの検査」に限る。種類 1 は `integration/` へ移し、種類 2 はヘッダー名から名前を導き、種類 3 は削除し、種類 4 は残す (推奨) | なし | 決定を補足 |
| 2026-12-06 15:20 | [Q-035](261205-porter-test-diagnostics-discussion.md#q-035-integration-へ移すテストの名前) | B: 末尾を `IntegrationTest` にそろえた名前にする (推奨) | なし | 決定を補足 |

## LADR-018 追加のサブモジュールとタグの移動の案件の順序

決定者: Tetsuo Honda  
最終更新日: 2026-12-06

### 背景と課題

範囲の拡大で、サブモジュールの cjson、zlib、lua、sqlite が書き込み先に加わりました (lua と sqlite は LADR-017)。案件 261205-test-tag-placement も、これらのサブモジュールのテスト ファイルの確認のタグを移すため、書き込みの順序を決める必要がありました。

### 得られた事実

- 案件 261205-test-tag-placement (最終仕様の承認待ち) は、作業の単位 U27 で、cjson、openssl、sqlite、lua、zlib のテスト ファイル (`cjsonTest/cjsonJsoncTest.cc`、`mockCjsonTest.cc` など) のタグを移します。
- この案件の最終仕様は、cplat とルートの app について、この案件の改名と分割を先にし、タグの移動を改名と分割の後のファイルに適用するとしています。

### 決定

追加のサブモジュールも、cplat とルートの app と同じく、この案件の改名、分割、再構成を先にします。案件 261205-test-tag-placement は、この案件のコミットの後のパスに対してタグを移します。openssl は、LADR-014 で変更しないため、この案件の書き込み先に含みません。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-06 13:40 | [Q-033](261205-porter-test-diagnostics-discussion.md#q-033-追加のサブモジュールとタグの移動の案件の順序) | A: この案件を先にする (cplat とルートの app と同じ順序) (推奨) | なし | 新規に決定 |
