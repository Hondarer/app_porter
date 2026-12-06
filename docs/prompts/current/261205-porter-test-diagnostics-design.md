<!--
生成元: agree-before-implement スキル
文書種別: 最終仕様 (design)
最終更新日時: 2026-12-06 14:43:31 JST
最終更新エージェント: claude code (Opus 5.5) / セッション ID: session_01KJc53R2XfgT46ezF35ydEq
稼働 OS: Linux (WSL)
上流文書: `261205-porter-test-diagnostics-overview.md` (全体管理文書)、`261205-porter-test-diagnostics-discussion.md` (検討用 Markdown)、`261205-porter-test-diagnostics-lightadr.md` (簡易 ADR)。いずれも削除されている場合があります。
再開手順: このファイルを開いたエージェントは、作業の前に agree-before-implement スキルを読み込んでください。上流文書の全体管理文書が存在する場合は、その再開手順に従って進行位置を確認し、決定事項を簡易 ADR で、判断の経緯を検討用 Markdown の Q&A で確認します。存在しない場合は、この文書を単体の最終仕様として扱います。最終更新エージェントのセッション情報や稼働 OS・最終更新日時が参照可能であれば再開時のコンテキストや環境差分の把握に利用し、別エージェントや別環境・別 OS からの引き継ぎ、担当変更によりセッションが見つからない場合も異常とせず、文書の記載から継続してください。
-->

# 261205 porter テストの命名と診断 最終仕様

ファイル名: `261205-porter-test-diagnostics-design.md`

## 目的

この案件は、次の 3 つを実現します。

- テストのディレクトリ名、ファイル名、スイート名を規範にそろえ、規範に命名の規則を明記します。テストを書く開発者とエージェントが、名前を規則から導けるようにします。
- porter の結合テストで、子プロセスの `porter-test` が待ち受けの開始に失敗したときに、理由をテストの出力から特定できるようにします。
- `porter-bench` の p7 が接続・登録で失敗したときに、止まった段階とクライアントを出力から特定できるようにし、連続実行で原因を調べます。

## 対象と範囲

### 対象

| 区分 | 内容 | 規模 |
| --- | --- | --- |
| 命名の規則の明記 | `framework/testfw/docs/how-to-test.md` に、ファイル名とスイート名の規則 (複数のファイルを持つディレクトリの接頭辞を含む)、ハイフンを含むソースのテストの規則、OS ごとに分けたソースのテストの規則、`TEST_SRCS` を空にしない例外とカバレッジ以外の目的で `TEST_SRCS` を使う例外を明記 | 1 ファイル |
| 改名 | ディレクトリ名、ファイル名、スイート名の変更と、`TEST_SRCS` を変えない `integration/` への移動 (R-01 から R-61) | 35 ディレクトリ (porter 8、cplat 7、zlib 1、ルートの app 19) と、名前だけを変えるファイル 3 か所 (R-01、R-18) とスイート 3 か所 (R-10、R-11、R-15)。このほか、`override-sample` のコマンドのテストの 2 ディレクトリの改名と `integration/` への移動 (R-19)、`TEST_SRCS` を持たない 7 ディレクトリの `integration/` への移動 (R-42、R-43、R-47 から R-51)、ヘッダーだけの検査と組の片方しかない OS ごとのソースのテストの 3 ディレクトリの改名 (R-44 から R-46)、改名しない 10 ディレクトリの 30 本のファイル名の変更 (R-52 から R-61) |
| 再構成 | ディレクトリ名と対象ソースの対応、`TEST_SRCS` の本数、ソースとディレクトリの対応の是正 (ディレクトリの統合、分離、新設、`TEST_SRCS` の変更、テストの移動。T-01 から T-21) と、mock の委譲の検査の削除 (T-22) | 規則から形が一意に決まらなかった 38 ディレクトリ (porter 4、cplat 21、cjson 2、lua 1、sqlite 1、zlib 1、openssl 1、ルートの app 7) のうち 23 ディレクトリを変更し、15 ディレクトリは規範に加える規則と例外に合うため変えない。ディレクトリの新設は 34、廃止は 12。このほか、T-21 で cjson の `cmd/cjsonTest/` を `integration/cjsonIntegrationTest/` へ移し、T-22 で cplat の `crt/parseMockTest/` を削除 |
| `TEST_SRCS` を持たないテストの是正 | `TEST_SRCS` を持たず `test/src/integration/` の外にあるテストの扱い | 11 ディレクトリ (cjson 2、lua 1、sqlite 1、zlib 1、cplat 4、struct-meta 1、process-orchestration-sample 1)。`integration/` へ移す 7 (R-42、R-43、R-47 から R-51)、ヘッダー名から名前を導く改名 1 (R-44)、削除 1 (T-22)、規範の例外として変えない 2 (`atomicTest`、`errorContractTest`) |
| 分割 | 複数のスイートを持つファイルを、スイートごとのファイルへ分割 | 20 本を 50 本へ (porter 5 本を 15 本、cplat 14 本を 32 本、ルートの app 1 本を 3 本) |
| 結合テストの診断 | porter の結合テストの、待機の失敗時の子プロセスの出力の提示と、`-l ERROR` の指定 | `porterSendRecvTest.cc` の待機 23 か所 |
| p7 の診断と調査 | `porter-bench.cc` の失敗のメッセージの分離と、Linux と Windows での反復 | 1 ファイルと、反復の実行 |

件数は、ルート 71e500cb、porter 0ac3525、cplat 309b218b、testfw ccd54c1 の作業ツリーで数えた値です。再構成と `TEST_SRCS` を持たないテストの内容は、ルート 2787f2af、porter d160ef2、cplat 581c0bbf、cjson 9a2d518、zlib 582690d、lua cd84249、sqlite b940ac4 の作業ツリーで確かめました。Git 管理下の `test/` 配下にあり、`TEST` 系のマクロを含む `.cc` の 370 本を、正規表現で走査しました。ディレクトリ名と対象ソースの対応 (R-20 から R-41 と、形が決まらない不適合) は、ルート 176bec13、porter 8f2cfde、cplat 79ea83bb の作業ツリーで、`app/*/test/src/` の `.cc` を含むディレクトリの `makepart.mk` と `makelocal.mk` から `TEST_SRCS` を読み、ディレクトリ名と比べた値です。

### 作業量と影響範囲

| 区分 | 件数 | 状態 |
| --- | --- | --- |
| 規則から名前が一意に決まる改名と移動 | R-01 から R-51 (35 ディレクトリと、R-19 の 2 ディレクトリ、`integration/` へ移す 7 ディレクトリ、R-44 から R-46 の 3 ディレクトリ) | 確定 |
| 改名しないディレクトリのファイル名の接頭辞 | 12 ディレクトリの 34 本 (R-01、R-52 から R-61、S-13、S-18) | R-55 の `statTimestampTest.cc` と S-18 の 1 本の名前を除き確定 |
| 再構成 | T-01 から T-22 (23 ディレクトリを変更。新設 34、廃止 12。このほか cjson の `cmd/cjsonTest/` の移動と、`parseMockTest/` の削除) | 確定 |
| 再構成で変えないディレクトリ | 15 ディレクトリ (OS ごとのソースのテスト 9、カバレッジ以外の目的で `TEST_SRCS` を使うテスト 6) | 確定 |
| `TEST_SRCS` を持たないテストで変えないディレクトリ | 2 ディレクトリ (`atomicTest`、`errorContractTest`) | 確定 |
| 名前に OS の接尾辞を含む既存のディレクトリ | 16 ディレクトリのうち 2 を改名 (R-45、R-46)。14 は変えない | 確定 |
| 分割 | 20 本を 50 本へ (S-01 から S-20) | 確定 |

語幹を付けた名前で同じ語が重なる場合は、残りの部分から語幹に含まれる語を除きます ([Q-040](261205-porter-test-diagnostics-discussion.md#q-040-語幹を付けた名前で同じ語が重なる場合のファイル名) の回答 B。R-55 の `statTimestampTest.cc` は `sysStatTimestampTest.cc`、S-18 の `etwSessionSubscribeIntegrationTest.cc` は `etwSessionIntegrationSubscribeTest.cc`)。

影響は次のとおりです。

- 書き込み先のリポジトリは、testfw、porter、cplat、zlib、cjson、lua、sqlite、ルート (calc、override-sample、service-sample、string-catalog-sample、struct-meta、process-orchestration-sample、tutorial、subfolder-sample) です。openssl は書き込み先に含みません。
- 改名は、テストの本体、`TEST_SRCS`、リンクの構成を変えないため、テストの件数、結果、カバレッジの値は変わりません。
- T-22 の削除で、cplat のテストの件数が 4 件減ります。
- 再構成は、`TEST_SRCS` とリンクの構成を変えるため、ディレクトリごとのカバレッジの値と、テストの通り方が変わることがあります。`ADD_SRCS` は override ヘッダーによる関数の置換とカバレッジの集計の対象にならないためです (`framework/makefw/docs/makeparts.md` の「TEST_SRCS と ADD_SRCS の選択基準」)。

### 対象外

- ハイフンを含むコマンドのテストの 19 ディレクトリ (cplat の `test/src/cmd/` の 12、ルートの app の 7) のうち、`override-sample` の 2 つ (R-19) を除く 17 ディレクトリの、ディレクトリ名とファイル名の変更。明記する規則に合っているため、変更しません。
- OS ごとに分けたソースのテストのうち、`net/socketTest/` を除く cplat の 9 ディレクトリと、組を OS ごとに別々のディレクトリで試験する 14 ディレクトリと、カバレッジ以外の目的で `TEST_SRCS` を使う 6 ディレクトリの、名前と形の変更。規範に加える規則と例外に合うため、変更しません (「命名の規則」と「再構成」の節)。
- `TEST_SRCS` を持たない `sync/atomicTest/` (ヘッダーだけの検査) と `errorContractTest/` (ライブラリ全体を対象とする検査) の変更。規範の例外に合うため、変更しません。
- porter の統合テスト (`integration/certificateTest/` など 5 つ) の名前の末尾を `IntegrationTest` にそろえる変更。`IntegrationTest` にそろえるのは、この案件で `integration/` へ移すテストだけです。
- `porter-test` の出力の契約の変更。起動の失敗時に OS のエラーを常に標準エラーへ出す変更は行いません。
- testfw のプロセス制御 (`framework/testfw/include/processController.h` と実装) の変更。
- テスト関数名 (`TEST` 系のマクロの第 2 引数) の命名の統一。
- p7 の失敗の原因の修正。原因を特定できた場合は、修正の内容を確認項目として追加し、回答を得てから行います。
- testfw のテスト。走査で不適合が見つかっていません。

## 仕様

### 命名の規則

`framework/testfw/docs/how-to-test.md` の「テストの構成単位」を、次のとおり変更します。

「ディレクトリ名を対象ソースに一致させる」の節に、次の趣旨を加えます。

```text
対象ソースのファイル名がハイフンを含む場合 (コマンドのソースなど) は、lowerCamelCase 化せず、
ソースのファイル名にそのまま Test を付けた名前とします。

prod/src/cmd/sample-command/sample-command.c
    -> test/src/cmd/sample-commandTest/
```

「テスト ファイルとスイート名を一致させる」の節に、次の趣旨を加えます。

```text
テスト ファイル名とスイート名は、lowerCamelCase で末尾に Test を付けた名前とします。

テスト ファイルを複数持つディレクトリでは、すべてのテスト ファイル名とスイート名を、
ディレクトリ名の語幹 (末尾の Test を除いた部分) で始まる名前とします。

test/src/libsampleTest/sampleNameTest/
   +- sampleNameTest.cc   sampleNameFooTest.cc   sampleNameBarTest.cc

対象ソースのファイル名がハイフンを含む場合は、テスト ファイル名を「ソースのファイル名 + Test」とし、
スイート名はハイフンをアンダースコアに置き換えた名前とします。

test/src/cmd/sample-commandTest/
   +- sample-commandTest.cc   TEST_F(sample_commandTest, ...)
```

「ファイル内に閉じた関数は inject で到達させる」の節 (161 行目) の例のパス `app/example/test/src/static-access/` を、改名の後の `app/tutorial/test/src/samplestaticTest/` (R-17) に改めます。この名前は規則どおりのため、例外の注記は書きません。

「ディレクトリ名を対象ソースに一致させる」の節に、OS ごとに分けたソースの規則として、次の趣旨を加えます。

```text
対象ソースが OS ごとに分かれている場合 (ファイル名の末尾が _linux または _windows) は、
OS の接尾辞を除いた名前からディレクトリ名を導きます。同じ語幹の OS ごとのソースと、
共通のソースを、1 つのディレクトリの TEST_SRCS に並べます。
1 回のビルドで中身がコンパイルされるのは組のうち 1 本だけのため、カバレッジは重複計上されません。
組を OS ごとに別々のディレクトリで試験する場合 (SKIP_BUILD で OS ごとにビルドを分ける場合など) に限り、
ディレクトリ名に OS の接尾辞を含めます。組の片方しかないソースは、接尾辞を除いた名前とします。

prod/libsrc/sample/sample_io_linux.c、sample_io_windows.c
    -> test/src/libsampleTest/sampleIoTest/   TEST_SRCS = sample_io_linux.c sample_io_windows.c
    または test/src/libsampleTest/sampleIoLinuxTest/ と sampleIoWindowsTest/
prod/libsrc/sample/sample_lsa_windows.c (Linux 版なし)
    -> test/src/libsampleTest/sampleLsaTest/
```

「TEST_SRCS を空にしない」の節の近くに、カバレッジ以外の目的で `TEST_SRCS` を使う例外として、次の趣旨を加えます。

```text
override ヘッダーによる置換を効かせるために、製品ソースのカバレッジ以外の目的で TEST_SRCS を使う場合
(mock ライブラリの試験の補助ソース、統合テストでの OS の mock の注入) は、理由を makepart.mk に書いたうえで認めます。
mock ライブラリの試験のディレクトリ名は「mock ライブラリ名 + Test」とします (例: mockCjsonTest)。
```

「TEST_SRCS を空にしない」の節の例外を、次の趣旨に改めます。

```text
例外は、ライブラリ全体を対象とする検査 (公開シンボル表の照合、公開 API 全件の契約の検査) と、
.c を持たずヘッダーだけで実装された対象の検査に限り、理由を makepart.mk に書きます。
ヘッダーだけの検査のディレクトリ名は、ヘッダーのファイル名から導きます (例: atomic.h -> atomicTest)。
ビルド済みのライブラリを呼び出して動作を確かめる試験は、統合テストとして test/src/integration/ に置きます。
```

OS ごとのソースを別々のディレクトリで試験している既存の 14 ディレクトリ (cplat の `account/accountLinuxTest/` と `accountWindowsTest/`、`accountTokenLinuxTest/` と `accountTokenWindowsTest/`、`prompt/promptLinuxTest/` と `promptWindowsTest/`、`service/serviceLinuxTest/` と `serviceWindowsTest/`、`session/sessionLinuxTest/` と `sessionWindowsTest/`、porter の `cmd/linux/tcpServerLinuxTest/` と `cmd/windows/tcpServerWindowsTest/`、process-orchestration-sample の `ipcTransportUnixLinuxTest/` と `ipcTransportUnixWindowsTest/`) は、上の規則に合うため変えません。組の片方しかないソースのテストのうち、接尾辞を含む名前の 2 つを改名します (R-45、R-46)。

`app/override-sample/test/src/cmd/override-sampleIoTest/` は、ソースのファイル名と `Test` の間に `Io` が入っており、上の規則に合いません。規則に語を加えることはせず、単体の試験を `cmd/override-sampleTest/` に改め、`TEST_SRCS` を持たない結合の試験を `integration/` へ移します (R-19)。

### 改名

改名は、ディレクトリとファイルの移動、スイート名の置換、サブ手順の名前の置換で構成します。テストの本体 (手順と確認の内容) は変えません。

サブ手順の名前がスイート名を含む場合は、定義 (`[サブ手順 名前=...]`) と参照 (`[サブ手順参照 名前=...]`) の両方を、新しいスイート名に置き換えます。スイート名を含まない名前 (`auth_pair.open` など) は変えません。

`<対象ソース名>.inject.c` と `<対象ソース名>.inject.h` は、対象ソースの名前に対応するため、名前を変えません。

テスト ファイルを複数持つディレクトリを改名する場合と、統合や移動でテスト ファイルを別の名前のディレクトリへ移す場合は、そのディレクトリのすべてのテスト ファイルの名前とスイート名を、新しいディレクトリ名の語幹 (末尾の `Test` を除いた部分) で始まる名前にします。

- すでに新しい語幹で始まるファイルは、名前を変えません (例: R-07 の `traceFileAllocFailureTest.cc`)。
- 新しい語幹で始まらないファイルは、ファイル名の先頭のうち元のディレクトリ名と共通する語を、新しい語幹に置き換えます (例: R-27 の `traceAllocFailureTest.cc` は `tracerAllocFailureTest.cc`)。共通する語がなければ、語幹を前に付けます (例: R-08 の `syslogFailureInjectionTest.cc` は `traceSyslogFailureInjectionTest.cc`)。
- 置き換えると移し先のほかのファイルと名前が重なる場合は、元のディレクトリ名のうち、移し先の対象を表す語以外の語を残し、別のファイルにします (例: T-19 の `porterTestOutputTracerTest.cc` は `porter-testTracerTest.cc`、T-20 の `structMetaIndexFailureTest.cc` は `indexFailureTest.cc`、T-15 で `potrSendThreadTest/` へ移すテストは `potrSendThreadPacketEmissionTest.cc`)。残す語がない場合は、作業を止めて確認項目を追加します。
- 対象ソースのファイル名がハイフンを含むディレクトリでは、ハイフンを含む語幹に区別の語を続け、スイート名はハイフンをアンダースコアに置き換えます (R-18 の `subfolder-sampleATest.cc` と同じ形)。
- 名前を変えるのは、スイートを定義するテスト ファイル (`.cc`) です。共有のヘッダーとテスト用の補助のソース (`traceSyncMock.h`、`trace_file_internal_stub.c`、`catalog_unreferenced_stubs.c` など) は、名前を変えません。

この規則は、改名しないディレクトリにも当てはめます (R-52 から R-61、S-13、S-18)。

語幹を付けた名前で、語幹と残りの部分に同じ語が重なる場合は、残りの部分から語幹に含まれる語を除きます ([Q-040](261205-porter-test-diagnostics-discussion.md#q-040-語幹を付けた名前で同じ語が重なる場合のファイル名) の回答 B)。たとえば `statTimestampTest.cc` に語幹 `sysStat` を付けると `sysStatTimestampTest.cc`、`etwSessionSubscribeIntegrationTest.cc` に語幹 `etwSessionIntegration` を付けると `etwSessionIntegrationSubscribeTest.cc` になります。

#### porter (サブモジュール app/porter)

パスは `app/porter/test/src/` からの相対パスです。括弧の中はテストの件数です。

| ID | 変更前 | 変更後 | スイート名 |
| --- | --- | --- | --- |
| R-01 | `integration/porterSendRecvTest/tcp_allocation_failure_test.cc` | `integration/porterSendRecvTest/porterSendRecvTcpAllocationFailureTest.cc` | `tcp_allocation_failure_test` を `porterSendRecvTcpAllocationFailureTest` (1) |
| R-02 | `libporter/auth_test/auth_test.cc` | `libporter/potrAuthTest/` の 4 本 (分割は S-05) | `auth_test` を `potrAuthTest` (16)、`auth_success_test` を `potrAuthSuccessTest` (1)、`auth_rejection_test` を `potrAuthRejectionTest` (1)、`auth_transport_test` を `potrAuthTransportTest` (7) |
| R-03 | `libporter/potr_peer_disconnect_test/potr_peer_disconnect_test.cc` | `libporter/potrPeerDisconnectTest/potrPeerDisconnectTest.cc` | `potrDisconnectPeerTest` を `potrPeerDisconnectTest` (8) |
| R-04 | `libporter/potr_service_send_test/potr_service_send_test.cc` | `libporter/potrServiceSendTest/potrServiceSendTest.cc` | `potrSendTest` を `potrServiceSendTest` (30) |
| R-20 | `libporter/configListServiceIdsTest/configListServiceIdsTest.cc` | `libporter/potrConfigListServiceIdsTest/potrConfigListServiceIdsTest.cc` | `configListServiceIdsTest` を `potrConfigListServiceIdsTest` (7) |
| R-21 | `libporter/configValidateFileTest/configValidateFileTest.cc` | `libporter/potrConfigValidateFileTest/potrConfigValidateFileTest.cc` | `configValidateFileTest` を `potrConfigValidateFileTest` (3) |
| R-22 | `libporter/resultTest/resultTest.cc` | `libporter/potrResultTest/potrResultTest.cc` | `resultTest` を `potrResultTest` (4) |
| R-23 | `libporter/certificateOutputTest/certificateOutputTest.cc` | `libporter/certificateTest/certificateTest.cc` | `certificateOutputTest` を `certificateTest` (14) |
| R-24 | `cmd/porterConfigCheckTest/porterConfigCheckTest.cc` | `cmd/porter-config-checkTest/porter-config-checkTest.cc` | `porterConfigCheckTest` を `porter_config_checkTest` (5) |

- R-01 は、サブ手順 `tcp_allocation_failure_test.SetUp` と `tcp_allocation_failure_test.TearDown` (定義は 148 行目と 207 行目、参照は 223 行目と 331 行目) の名前も変えます。
- R-02 の対象ソースは `prod/libsrc/porter/security/potr_auth.c` です。ディレクトリの `data/` (試験用の証明書) と `makepart.mk` も、新しいディレクトリへ移ります。`data/` への参照を、次のとおり更新します。

    | ファイル | 箇所 |
    | --- | --- |
    | `app/porter/test/src/integration/certificateTest/certificate_test_support.h` | 64 行目 |
    | `app/porter/bin/interop_matrix.py` | 39 行目 (`CERTIFICATE_DIRECTORY`) |
    | `app/porter/bin_test/test_interop_matrix.py` | 137、147、321、322 行目 |
    | `app/porter/docs/interop-test.md` | 107 行目 |

- R-03 は、サブ手順 `potrDisconnectPeerTest.SetUp` と `.TearDown` の名前も変えます。
- R-04 は、サブ手順 `potrSendTest.SetUp`、`.TearDown`、`.popQueuedElem` の名前も変えます。
- R-20 から R-24 の対象ソースは、順に `prod/libsrc/porter/api/potr_config_list_service_ids.c`、`api/potr_config_validate_file.c`、`infra/potr_result.c`、`security/certificate.c`、`prod/src/cmd/porter-config-check/porter-config-check.c` です。新しい名前は、規範の「ディレクトリ名を対象ソースに一致させる」(R-24 はハイフンを含むソースの規則) と、ファイルが 1 本の場合はディレクトリ名と同じ名前にする規則から一意に決まります。
- R-23 は、サブ手順 `certificateOutputTest.SetUp`、`.TearDown`、`.PrepareClient` の名前も変えます。新しい名前 `certificateTest` は `integration/certificateTest/` と同じですが、親のディレクトリが異なり、実行ファイルとテストの結果はディレクトリごとに作られます。同じ app で同じ名前のテスト ディレクトリを持つ例は、calc (`cmd/addTest/` と `libcalcbaseTest/addTest/`) にあります。

#### cplat (サブモジュール app/cplat)

パスは `app/cplat/test/src/libcplatTest/trace/` からの相対パスです。

| ID | 変更前 | 変更後 | スイート名 | 対象ソース |
| --- | --- | --- | --- | --- |
| R-05 | `trace_etwTest/trace_etwTest.cc` | `traceEtwTest/traceEtwTest.cc` | `trace_etwTest` を `traceEtwTest` (4) | `trace/backends/etw/trace_etw.c` |
| R-06 | `trace_etw_sessionTest/trace_etw_sessionTest.cc` | `traceEtwSessionTest/traceEtwSessionTest.cc` | `trace_etw_sessionTest` を `traceEtwSessionTest` (14) | `trace/backends/etw/trace_etw_session.c` |
| R-07 | `trace_fileTest/trace_fileTest.cc` | `traceFileTest/traceFileTest.cc` | `trace_fileTest` を `traceFileTest` (36) | `trace/backends/file/trace_file.c` |
| R-08 | `trace_syslogTest/trace_syslogTest.cc` | `traceSyslogTest/traceSyslogTest.cc` | `trace_syslogTest` を `traceSyslogTest` (11) | `trace/backends/syslog/trace_syslog.c` |
| R-25 | `../service/serviceCommonTest/serviceCommonTest.cc` | `../service/serviceTest/serviceTest.cc` | `serviceCommonTest` を `serviceTest` (21) | `service/service.c` |
| R-26 | `../test/syslogFdTest/syslogFdTest.cc` | `../test/syslogTestTest/syslogTestTest.cc` | `syslogFdTest` を `syslogTestTest` (2) | `test/syslog_test.c` |
| R-27 | `traceTest/` の 5 本 | `tracerTest/` の 5 本 (下の注記) | `traceTest` を `tracerTest` (58)、`traceResidualTest` を `tracerResidualTest` (1)、`traceAllocFailureTest` を `tracerAllocFailureTest` (4)、`traceCoverageTest` を `tracerCoverageTest` (19)、`traceHookTest` を `tracerHookTest` (15)、`traceShutdownTest` を `tracerShutdownTest` (1) | `trace/tracer.c` |
| R-44 | `../base/platformFeatureTest/platformFeatureTest.cc` | `../base/platformTest/platformTest.cc` | `platformFeatureTest` を `platformTest` (1) | `include/cplat/base/platform.h` (ヘッダーだけの検査) |
| R-45 | `../account/accountLsaWindowsTest/accountLsaWindowsTest.cc` | `../account/accountLsaTest/accountLsaTest.cc` (分割は S-06) | `accountLsaWindowsTest` を `accountLsaTest` (19)、`accountLsaWindowsLogonFailureTest` を `accountLsaLogonFailureTest` (1) | `account/account_lsa_windows.c` |

- R-07 のディレクトリにある `traceFileAllocFailureTest.cc`、`traceFileCoverageTest.cc`、`traceFileRegistryTest.h` は、ディレクトリの移動だけで、名前は変えません。`traceFileCoverageTest.cc` は S-19 で分割します。
- R-08 のディレクトリにある `syslogFailureInjectionTest.cc` (スイート `syslogFailureInjectionTest`、24 件) は、`traceSyslogFailureInjectionTest.cc` (スイート `traceSyslogFailureInjectionTest`) に改めます。
- R-25 から R-27 の新しい名前は、規範の「ディレクトリ名を対象ソースに一致させる」から一意に決まります。R-26 の対象ソース `syslog_test.c` は、cplat の製品のテスト支援のソース (`prod/libsrc/cplat/test/`) で、規則どおりの名前は `syslogTestTest` です。
- R-27 は、`traceTest.cc` を `tracerTest.cc` (S-17 で分割)、`traceAllocFailureTest.cc` を `tracerAllocFailureTest.cc`、`traceCoverageTest.cc` を `tracerCoverageTest.cc`、`traceHookTest.cc` を `tracerHookTest.cc`、`traceShutdownTest.cc` を `tracerShutdownTest.cc` に改めます。5 つのスイート名を含むサブ手順の名前 (定義 9 か所、参照 186 か所) も、`tracer` で始まる名前に変えます。`traceSyncMock.h`、`trace_file_internal_stub.c`、`tracer.inject.c`、`tracer.inject.h` は、名前を変えません。
- R-44 は、ヘッダーだけの検査のディレクトリ名をヘッダーのファイル名から導く規則によります。`base/` に同じ名前のディレクトリはありません。テスト ディレクトリの `platformFeatureProbe.c` は、補助のソースのため名前を変えません。
- R-45 は、組の片方しかないソースのテストを接尾辞を除いた名前にそろえる規則によります。`SKIP_BUILD = LINUX` はそのままです。
- これらのディレクトリ名は、makefile、CI、正本文書のどこからも名前で参照されていません (`git grep` で確認)。

#### zlib、cjson、lua、sqlite (サブモジュール app/zlib、app/cjson、app/lua、app/sqlite)

| ID | 変更前 | 変更後 | スイート名 | 対象ソース |
| --- | --- | --- | --- | --- |
| R-28 | zlib `test/src/cmd/sampleTest/sampleTest.cc` | `test/src/cmd/zlibSampleTest/zlibSampleTest.cc` | `sampleTest` を `zlibSampleTest` (4) | `prod/src/cmd/zlib_sample/zlib_sample.c` |
| R-47 | cjson `test/src/cmd/cjsonJsoncDynamicLoadTest/cjsonJsoncDynamicLoadTest.cc` | `test/src/integration/cjsonJsoncDynamicLoadIntegrationTest/cjsonJsoncDynamicLoadIntegrationTest.cc` | `cjsonJsoncDynamicLoadTest` を `cjsonJsoncDynamicLoadIntegrationTest` (1) | なし (統合テスト) |
| R-48 | cjson `test/src/cmd/cjsonIntegerTest/cjsonIntegerTest.cc` | `test/src/integration/cjsonIntegerIntegrationTest/cjsonIntegerIntegrationTest.cc` | `cjsonIntegerTest` を `cjsonIntegerIntegrationTest` (12) | なし (統合テスト) |
| R-49 | lua `test/src/cmd/luaTest/luaTest.cc` | `test/src/integration/luaIntegrationTest/luaIntegrationTest.cc` | `luaTest` を `luaIntegrationTest` (3) | なし (統合テスト) |
| R-50 | sqlite `test/src/cmd/sqliteTest/sqliteTest.cc` | `test/src/integration/sqliteIntegrationTest/sqliteIntegrationTest.cc` | `sqliteTest` を `sqliteIntegrationTest` (3) | なし (統合テスト) |
| R-51 | zlib `test/src/cmd/zlibTest/zlibTest.cc` | `test/src/integration/zlibIntegrationTest/zlibIntegrationTest.cc` | `zlibTest` を `zlibIntegrationTest` (8) | なし (統合テスト) |

- R-47 から R-51 は、`TEST_SRCS` を持たず、ビルド済みのライブラリを呼び出して動作を確かめる試験で、規範の「統合テストは `TEST_SRCS` を宣言しない」に当たるため、`test/src/integration/` へ移します。`makepart.mk` (リンクの構成と理由のコメント) と `.gitignore` も移ります。理由のコメントがない zlib の `makepart.mk` には、統合テストである旨のコメントを書き足します。
- 4 つのリポジトリとも `test/src/integration/` がないため、`integration/makefile` (makefw のテンプレート) を新設します。lua と sqlite は、移した後に `test/src/cmd/` が空になるため、`cmd/makefile` を削除します。
- cjson の `cmd/cjsonTest/` の `cjsonTest.cc` は、再構成 T-21 の後に `integration/cjsonIntegrationTest/` へ移します (T-21)。
- 次の参照を更新します。cjson の `README.md` の 115 行目 (`test/src/cmd/cjsonTest/`)、lua の `README.md` の 33 行目と 80 行目 (`test/src/cmd/luaTest/`)、sqlite の `README.md` の 79 行目 (`test/src/cmd/sqliteTest/`)、zlib の `README.md` の 114 行目 (`zlibTest`)。

#### ルートの app

| ID | 変更前 | 変更後 | スイート名 |
| --- | --- | --- | --- |
| R-09 | `app/override-sample/test/src/libbase/libbase_lifecycleTest/libbase_lifecycleTest.cc` | `app/override-sample/test/src/libbase/libbaseLifecycleTest/libbaseLifecycleTest.cc` | `libbase_lifecycleTest` を `libbaseLifecycleTest` (3) |
| R-10 | `app/calc/test/src/cmd/shared-and-static-calcTest/shared-and-static-calcTest.cc` | 変更なし | `shared_and_static_addTest` を `shared_and_static_calcTest` (3) |
| R-11 | `app/service-sample/test/src/cmd/service-sampleTest/service-sampleTest.cc` | 変更なし | `serviceSampleTest` を `service_sampleTest` (19) |
| R-12 | `app/struct-meta/test/src/jsonDecodeTest/jsonDecodeTest.cc` | `app/struct-meta/test/src/decodeTest/decodeTest.cc` | `JsonDecodeTest` (9) と `jsonDecodeTest` (2) を、1 つのスイート `decodeTest` (11) にする |
| R-13 | `app/struct-meta/test/src/jsonEncodeTest/jsonEncodeTest.cc` | `app/struct-meta/test/src/encodeTest/encodeTest.cc` | `JsonEncodeTest` (6) と `jsonEncodeTest` (2) を、1 つのスイート `encodeTest` (8) にする |
| R-14 | `app/struct-meta/test/src/structMetaPatchTest/structMetaPatchTest.cc` | `app/struct-meta/test/src/patchTest/patchTest.cc` | `StructMetaPatchTest` を `patchTest` (18) |
| R-15 | `app/process-orchestration-sample/test/src/libprocess_orchestrationTest/ipcUnitTest/ipcUnitTest.cc` | R-43 の `integration/ipcIntegrationTest/` の 3 本 (分割は S-20) | `ipcUnitTest` を `ipcIntegrationTest` (1)、`IpcBackendTest` を `ipcIntegrationBackendTest` (12)、`IpcLinuxRawTest` を `ipcIntegrationLinuxRawTest` (3) |
| R-16 | `app/tutorial/test/src/param-test/param-test1.cc`、`param-test2.cc`、`param-test3.cc` | `app/tutorial/test/src/paramTest/paramTest1Test.cc`、`paramTest2Test.cc`、`paramTest3Test.cc` | `ParamTest1Test` を `paramTest1Test` (1)、`ParamTest2Test` を `paramTest2Test` (1)、`ParamTest3Test` を `paramTest3Test` (1) |
| R-17 | `app/tutorial/test/src/static-access/static-access.cc` | `app/tutorial/test/src/samplestaticTest/samplestaticTest.cc` | `test_static_access` を `samplestaticTest` (1) |
| R-18 | `app/subfolder-sample/test/src/libsubfolder-sampleTest/subfolder-sampleTest/subfolder_a/subfolder-sampleTest_a.cc`、`subfolder_b/subfolder-sampleTest_b.cc` | 同じディレクトリの `subfolder-sampleATest.cc`、`subfolder-sampleBTest.cc` | `subfolder_sampleTest_a` を `subfolder_sampleATest` (1)、`subfolder_sampleTest_b` を `subfolder_sampleBTest` (1) |
| R-19 | `app/override-sample/test/src/cmd/override-sampleTest/override-sampleTest.cc` | `app/override-sample/test/src/integration/overrideSampleIntegrationTest/overrideSampleIntegrationTest.cc` | `override_sampleTest` を `overrideSampleIntegrationTest` (7) |
| | `app/override-sample/test/src/cmd/override-sampleIoTest/override-sampleIoTest.cc` | `app/override-sample/test/src/cmd/override-sampleTest/override-sampleTest.cc` | `override_sampleIoTest` を `override_sampleTest` (9) |
| R-29 | `app/calc/test/src/libcalcbaseTest/addTest/addTest.cc` | `app/calc/test/src/libcalcbaseTest/calcbaseAddTest/calcbaseAddTest.cc` | `addTest` を `calcbaseAddTest` (3) |
| R-30 | `app/calc/test/src/libcalcbaseTest/subtractTest/subtractTest.cc` | `app/calc/test/src/libcalcbaseTest/calcbaseSubtractTest/calcbaseSubtractTest.cc` | `subtractTest` を `calcbaseSubtractTest` (12) |
| R-31 | `app/calc/test/src/libcalcbaseTest/multiplyTest/multiplyTest.cc` | `app/calc/test/src/libcalcbaseTest/calcbaseMultiplyTest/calcbaseMultiplyTest.cc` | `multiplyTest` を `calcbaseMultiplyTest` (4) |
| R-32 | `app/calc/test/src/libcalcbaseTest/divideTest/divideTest.cc` | `app/calc/test/src/libcalcbaseTest/calcbaseDivideTest/calcbaseDivideTest.cc` | `divideTest` を `calcbaseDivideTest` (5) |
| R-33 | `app/string-catalog-sample/test/src/libsamplecatalog/contextTest/contextTest.cc` | `app/string-catalog-sample/test/src/libsamplecatalog/samplecatalogContextTest/samplecatalogContextTest.cc` | `contextTest` を `samplecatalogContextTest` (3) |
| R-34 | `app/struct-meta/test/src/structMetaSampleIoTest/structMetaSampleIoTest.cc` | `app/struct-meta/test/src/structMetaSampleTest/structMetaSampleTest.cc` | `structMetaSampleIoTest` を `structMetaSampleTest` (8) |
| R-35 | `app/struct-meta/test/src/structMetaBuildTest/structMetaBuildTest.cc` | `app/struct-meta/test/src/buildTest/buildTest.cc` | `structMetaBuildTest` を `buildTest` (5) |
| R-36 | `app/struct-meta/test/src/jsonFileTest/jsonFileTest.cc` | `app/struct-meta/test/src/fileTest/fileTest.cc` | `jsonFileTest` を `fileTest` (2) |
| R-37 | `app/struct-meta/test/src/structMetaBytesTest/structMetaBytesTest.cc` | `app/struct-meta/test/src/bytesTest/bytesTest.cc` | `structMetaBytesTest` を `bytesTest` (5) |
| R-38 | `app/struct-meta/test/src/structMetaParseDocTest/structMetaParseDocTest.cc` | `app/struct-meta/test/src/docTest/docTest.cc` | `structMetaParseDocTest` を `docTest` (13) |
| R-39 | `app/struct-meta/test/src/structMetaPrintTest/structMetaPrintTest.cc` | `app/struct-meta/test/src/printTest/printTest.cc` | `structMetaPrintTest` を `printTest` (12) |
| R-40 | `app/struct-meta/test/src/structMetaLayoutTest/structMetaLayoutTest.cc` | `app/struct-meta/test/src/layoutTest/layoutTest.cc` | `structMetaLayoutTest` を `layoutTest` (5) |
| R-41 | `app/struct-meta/test/src/structMetaCatalogIndexFailureTest/structMetaCatalogIndexFailureTest.cc` | `app/struct-meta/test/src/catalogTest/catalogTest.cc` | `structMetaCatalogIndexFailureTest` を `catalogTest` (1) |
| R-42 | `app/struct-meta/test/src/structMetaCatalogTest/structMetaCatalogTest.cc` | `app/struct-meta/test/src/integration/structMetaCatalogIntegrationTest/structMetaCatalogIntegrationTest.cc` | `structMetaCatalogTest` を `structMetaCatalogIntegrationTest` (6) |
| R-43 | `app/process-orchestration-sample/test/src/libprocess_orchestrationTest/ipcUnitTest/ipcUnitTest.cc` | `app/process-orchestration-sample/test/src/integration/ipcIntegrationTest/ipcIntegrationTest.cc` (分割は S-20) | R-15 のとおり |
| R-46 | `app/process-orchestration-sample/test/src/libprocess_orchestrationTest/ipcTransportPipeWindowsTest/` の 2 本 | `app/process-orchestration-sample/test/src/libprocess_orchestrationTest/ipcTransportPipeTest/` の `ipcTransportPipeTest.cc`、`ipcTransportPipeProtectionTest.cc` | `ipcTransportPipeWindowsTest` を `ipcTransportPipeTest` (8)、`ipcTransportPipeWindowsProtectionTest` を `ipcTransportPipeProtectionTest` (3) |

- R-09 は、サブ手順 `libbase_lifecycleTest.SetUp` の名前も変えます。
- R-10 は、サブ手順 `shared_and_static_addTest.SetUp` の名前も変えます。
- R-12 と R-13 は、どちらのスイートもフィクスチャを持たない `TEST` で定義されており、テスト関数名の重複はありません。対象ソースは `prod/libsrc/struct_meta/json/decode.c` と `json/encode.c` で、ディレクトリ名は規範の「ディレクトリ名を対象ソースに一致させる」から決まります。
- R-14 は、サブ手順 `StructMetaPatchTest.expect_inputs` (定義 1 か所、参照 11 か所) と `structMetaPatchTest.copy_line` の名前も、`patchTest.` で始まる名前に変えます。
- R-16 は、対象ソースを持たないため、いまの名前を lowerCamelCase にして `Test` を付けます (確認項目 Q-011 の回答)。試験対象のクラス (`ParamTest1` など) の名前は変えません。
- R-17 は、規範の「ディレクトリ名を対象ソースに一致させる」に従い、対象ソース `sample-static-lib/samplestatic.c` から導きます。規則の例外ではありません。あわせて、次の参照を更新します。

    | ファイル | 内容 |
    | --- | --- |
    | `app/tutorial/test/src/static-access/makepart.mk` (移動後は `samplestaticTest/makepart.mk`) | 7 行目の `INCDIR` のパス |
    | `app/tutorial/test/src/static-access/README.md` (移動後) | 見出し、ファイル名、スイート名、`cd` のパス (1、17、120 行目など) |
    | `app/tutorial/test/src/static-access/sample-static-lib/README.md` (移動後) | 7、52、74 行目 |
    | `app/tutorial/README.md` | 10 行目のリンク |
    | `framework/testfw/docs/how-to-test.md` | 161 行目の例のパス |
    | `.vscode/c_cpp_properties.json` | 65 行目と 145 行目。`framework/makefw/bin/sync_c_cpp_properties.sh --write` で同期し、手作業では編集しません |

- R-18 のディレクトリ `subfolder-sampleTest/` と `subfolder-sampleTest.cc` (スイート `subfolder_sampleTest`) は変えません (確認項目 Q-013 の回答)。このテストは、ライブラリ `libsubfolder-sample` の 3 本のソース (`func.c`、`subfolder_a/func_a.c`、`subfolder_b/func_b.c`) を 1 つの実行ファイルで試験する例で、単一の対象ソースを持たないテストとして扱い、ディレクトリ名を AC-02 の判定から除きます。
- R-19 の `override-sampleTest/` (変更前) は `TEST_SRCS` を持たず、ビルド済みのコマンドを子プロセスとして起動する結合の試験で、規範の「統合テストは `TEST_SRCS` を宣言しない」に当たります。`override-sampleIoTest/` は `override-sample.c` を対象ソースとする単体の試験です。作業は次の順に行います。
    1. `cmd/override-sampleTest/` を `integration/overrideSampleIntegrationTest/` へ移し、`test/src/integration/makefile` (makefw のテンプレート) を新設します。`TEST_SRCS` を指定しない理由のコメントだけを書いた `makepart.mk` を新設します。サブ手順 `override_sampleTest.SetUp`、`.TearDown`、`.createConfigFile` を `overrideSampleIntegrationTest.` で始まる名前に変えます。
    2. `cmd/override-sampleIoTest/` を `cmd/override-sampleTest/` へ移します。`makepart.mk` と `.gitignore` も移ります。サブ手順 `override_sampleIoTest.disable_console_init` を `override_sampleTest.disable_console_init` に変えます。ファイルの冒頭のコメントが先例として挙げる `structMetaSampleIoTest` を、R-34 の後の `structMetaSampleTest` に改めます。
    3. 2 つのディレクトリ名とスイート名は、テスト ディレクトリの外から参照されていません (`git grep` で確認)。
- R-20 から R-41 は、規範の「ディレクトリ名を対象ソースに一致させる」と、ファイルが 1 本の場合はディレクトリ名と同じ名前にする規則から、新しい名前が一意に決まります。対象ソースは、R-29 から R-32 が `prod/libsrc/calcbase/calcbase_<演算>.c`、R-33 が `prod/libsrc/samplecatalog/samplecatalog_context.c`、R-34 が `prod/src/cmd/struct-meta-sample/struct_meta_sample.c`、R-35 から R-41 が `prod/libsrc/struct_meta/` 配下の `catalog/build.c`、`json/file.c`、`meta/bytes.c`、`parse/doc.c`、`print/print.c`、`layout/layout.c`、`catalog/catalog.c` です。
- R-35 の旧い名前 `structMetaBuildTest` は、`app/struct-meta/test/src/structMetaCatalogTest/makepart.mk` のコメントが参照しています。新しい名前に改めます。
- R-42 と R-43 は、`TEST_SRCS` を持たず、複数のコンポーネントを実際に動かす試験 (R-42 は `struct_meta` と `cplat`、R-43 は `process_orchestration` と `cplat`) で、規範の「統合テストは `TEST_SRCS` を宣言しない」に当たるため、`test/src/integration/` へ移します。`TEST_SRCS` とリンクの構成は変えません。struct-meta には `test/src/integration/` がないため、`integration/makefile` (makefw のテンプレート) を新設します。R-43 は `makepart.mk` を持たず、app の `test/makepart.mk` の `LIBS += process_orchestration cplat` でリンクします。

    `integration/` へ移すテストのディレクトリ名は、末尾を `IntegrationTest` にそろえます。ファイル名とスイート名は、ファイル名の規則 (元のディレクトリ名と共通する語を新しい語幹に置き換える) に従います。R-43 は、`ipcUnitTest` の `Unit` を除いた `ipcIntegration` を語幹にします。スイート名を含むサブ手順の名前も変えます。`app/process-orchestration-sample/docs/verification-guide.md` の 43 行目の `ipcUnitTest` を `ipcIntegrationTest` に改めます。
- R-46 は、組の片方しかないソースのテストを接尾辞を除いた名前にそろえる規則によります。2 本ともファイル全体を `#if defined(PLATFORM_WINDOWS)` で囲んでおり、Windows だけで試験されます。サブ手順の名前 (11 か所) もスイート名に合わせて変えます。`app/process-orchestration-sample/docs/verification-guide.md` の 44 行目から 46 行目の参照を改めます。

#### 改名しないディレクトリのファイル名

ディレクトリ名は変えず、ディレクトリ名の語幹で始まらないテスト ファイルの名前とスイート名を、ファイル名の規則で改めます。スイート名を含むサブ手順の名前も変えます。

| ID | ディレクトリ | 変更前 | 変更後 |
| --- | --- | --- | --- |
| R-52 | cplat `libcplatTest/crt/pathNameTest/` | `pathBasenameTest.cc`、`pathDirnameTest.cc`、`pathExtensionTest.cc`、`pathJoinTest.cc`、`pathStripExtensionTest.cc` | `pathNameBasenameTest.cc`、`pathNameDirnameTest.cc`、`pathNameExtensionTest.cc`、`pathNameJoinTest.cc`、`pathNameStripExtensionTest.cc` |
| R-53 | cplat `libcplatTest/crt/stdioTest/` | `fgetsTest.cc`、`freopenTest.cc`、`scanfTest.cc`、`snprintfTest.cc` | `stdioFgetsTest.cc`、`stdioFreopenTest.cc`、`stdioScanfTest.cc`、`stdioSnprintfTest.cc` |
| R-54 | cplat `libcplatTest/crt/stdlibTest/` | `allocTest.cc`、`basicTypeParseTest.cc`、`envTest.cc`、`fixedWidthParseTest.cc`、`parseTest.cc` | `stdlibAllocTest.cc`、`stdlibBasicTypeParseTest.cc`、`stdlibEnvTest.cc`、`stdlibFixedWidthParseTest.cc`、`stdlibParseTest.cc` |
| R-55 | cplat `libcplatTest/crt/sysStatTest/` | `fileStatIsRegularTest.cc`、`makedirsTest.cc`、`pathConversionTest.cc`、`rmdirTest.cc`、`statTimestampTest.cc` | `sysStatFileStatIsRegularTest.cc`、`sysStatMakedirsTest.cc`、`sysStatPathConversionTest.cc`、`sysStatRmdirTest.cc`、`sysStatTimestampTest.cc` |
| R-56 | cplat `libcplatTest/crt/unistdTest/` | `accessTest.cc`、`fdTest.cc`、`isattyTest.cc` | `unistdAccessTest.cc`、`unistdFdTest.cc`、`unistdIsattyTest.cc` |
| R-57 | cplat `libcplatTest/prompt/pinnedPromptTest/` | `pinnedFailureTest.cc` | `pinnedPromptFailureTest.cc` |
| R-58 | cplat `libcplatTest/runtime/memoryLockTest/` | `secureZeroTest.cc` | `memoryLockSecureZeroTest.cc` |
| R-59 | cplat `libcplatTest/string_catalog/stringCatalogFormatTest/` | `stringCatalogVerifyTest.cc` | `stringCatalogFormatVerifyTest.cc` |
| R-60 | cplat `libcplatTest/string_catalog/stringCatalogRenderTest/` | `stringCatalogValidateTest.cc` | `stringCatalogRenderValidateTest.cc` |
| R-61 | porter `integration/porterSendRecvTest/` | `handleConcurrencyTest.cc`、`nonblockingStopIntegrationTest.cc`、`pathGroupReportTest.cc`、`tcpMultipathTest.cc` | `porterSendRecvHandleConcurrencyTest.cc`、`porterSendRecvNonblockingStopIntegrationTest.cc`、`porterSendRecvPathGroupReportTest.cc`、`porterSendRecvTcpMultipathTest.cc` |

- スイート名は、各ファイルのスイート 1 つを、新しいファイル名と同じ名前に改めます (例: `allocTest` を `stdlibAllocTest`)。テストの件数は変わりません。
- porter の `porterSendRecvTest/` のもう 1 本 (`tcp_allocation_failure_test.cc`) は R-01 で改めます。
- 分割 S-13 と S-18 で生じるファイルの名前も、この規則で決めます (「分割」の表)。

`framework/testfw/bin_test/test_results_markdown.py` の 146 行目の文字列 `test_static_access.test` は、Markdown の変換の入力の例で、tutorial のスイートを参照していないため、変えません。

### 再構成

次の 38 ディレクトリは、ディレクトリ名と対象ソースの対応、`TEST_SRCS` の本数、ソースとディレクトリの対応のいずれかが規範に合わず、規範のいまの文面からは是正の形が一意に決まりません。次の規則で是正します。

- `TEST_SRCS` は、対象ソース 1 本 (OS ごとに分けたソースは、同じ語幹の組と共通のソース) にします。
- `TEST_SRCS` から外したソースのうち、そのソースを `TEST_SRCS` に持つディレクトリがあるものは、リンクに必要な場合に `ADD_SRCS` へ移します。ないものは、ディレクトリを新設して `TEST_SRCS` に指定します。
- テストは、主に試験する (分岐へ到達させる) 対象ソースのディレクトリへ移します。振り分けは着手の時点で決め、変更の前後のスイートとテスト関数の対応を、全体管理文書の反映と検証の記録に残します。
- `ADD_SRCS` へ移したことで失敗するテスト (override ヘッダーによる置換や inject に頼るもの) は、そのソースのディレクトリへ移します。
- 次の場合は、作業を止めて扱いを確認項目として追加します。複数のソースの `static` 関数を同時に使うなど、振り分けられないテストがある場合。新設するディレクトリへ移すテストが見つからない場合。
- 移したテストが使う `<対象ソース名>.inject.c` と `.inject.h` は、そのソースのディレクトリへ移します。移し先にすでにある場合は、1 組にまとめます。
- 移したファイルの名前は、「改名」の節のファイル名の規則に従います。新設するディレクトリのファイルが 1 本になる場合は、ディレクトリ名と同じ名前にします。
- 親のディレクトリは変えません。新設するディレクトリは、元のディレクトリと同じ親に置き、makefw のテンプレートの `makefile` を置きます。
- 複数の新しいディレクトリが使う共有のヘッダーは、親のディレクトリへ移し、`INCDIR` で参照します (cplat の `string_catalog/filterTestSupport.h` と同じ形)。

#### OS ごとに分けたソースのテスト

| ID | 変更前 | 変更後 |
| --- | --- | --- |
| T-01 | cplat の `test/src/libcplatTest/net/socketTest/` (`TEST_SRCS` は `socket_linux.c`、`socket_windows.c`、`socket_watch_linux.c`、`socket_watch_windows.c`。`socketTest.cc` の 86 件) | `net/socketTest/` (`socket_linux.c`、`socket_windows.c`) と、新設の `net/socketWatchTest/` (`socket_watch_linux.c`、`socket_watch_windows.c`)。`socket_watch_*.c` を主に試験するテスト (テスト関数名が `watch_` で始まる 30 件が候補) を `socketWatchTest/socketWatchTest.cc` (スイート `socketWatchTest`) へ移す |

cplat の `runtime/processPriorityTest/`、`crypto/cryptoTest/`、`crypto/randomTest/`、`mmap/mmapTest/`、`sync/syncTest/`、`net/endpointTest/`、`runtime/stackLimitTest/`、`crt/tempDirTest/`、`crt/tempFileTest/` は、「命名の規則」の OS ごとのソースの規則に合うため、変えません。

#### 主たる対象がディレクトリ名から決まるテスト

| ID | ディレクトリ | `TEST_SRCS` (変更後) | `ADD_SRCS` へ移すソース | 新設するディレクトリ (`TEST_SRCS`) |
| --- | --- | --- | --- | --- |
| T-02 | cplat `clock/localTimeTest/` | `local_time.c` | `calendar.c`、`utc_time.c`、`timespan.c` と、リンクに必要な場合は `clock_local_rules_*.c` | `clock/clockLocalRulesTest/` (`clock_local_rules_linux.c`、`clock_local_rules_windows.c`) |
| T-03 | cplat `clock/utcTimeTest/` | `utc_time.c` | `calendar.c` | なし |
| T-04 | cplat `crt/sysStatTest/` | `sys_stat.c` | `sys_stat_format.c` | なし |
| T-05 | cplat `runtime/symLoaderInitTest/` | `sym_loader_init.c` | `sym_loader_dispose.c` | なし |
| T-06 | cplat `runtime/symLoaderResolveTest/` | `sym_loader_resolve.c` | `sym_loader_dispose.c` | なし |
| T-07 | cplat `locale/uiLanguageTest/` | `ui_language.c` | `ui_language_tag.c` | `locale/uiLanguageTagTest/` (`ui_language_tag.c`)。S-10 で分けた `uiLanguageTagTest.cc` (6) を移す |
| T-08 | cplat `service/serviceLinuxTest/` | `service_linux.c` | `service_linux_events.c` | `service/serviceLinuxEventsTest/` (`service_linux_events.c`。`SKIP_BUILD = WINDOWS`)。`service_linux_events.inject.c` と `.inject.h` を移す |
| T-09 | service-sample `cmd/service-sampleTest/` | `service-sample.c` | `service-sample-impl.c` | `cmd/service-sample-implTest/` (`service-sample-impl.c`)。ファイルは `service-sample-implTest.cc` (スイート `service_sample_implTest`) |
| T-10 | string-catalog-sample `cmd/sampleMessagesTest/` | `gen/sample_messages.c` | `gen/sample_metrics.c`、`gen/sample_trace.c` | `cmd/sampleMetricsTest/` (`gen/sample_metrics.c`)、`cmd/sampleTraceTest/` (`gen/sample_trace.c`) |

#### 主たる対象がディレクトリ名から決まらないテスト

元のディレクトリを廃止し、ソースごとのディレクトリへテストを振り分けます。

| ID | 変更前 | 変更後 (`TEST_SRCS` はディレクトリ名に対応するソース 1 本) |
| --- | --- | --- |
| T-11 | cplat `libcplatTest/hashtable/hashtableTest/` (ソース 8 本、17 ファイル、175 件) | `hashtable/` の `hashtableLayoutTest/`、`hashtableKeyTest/`、`hashtableArenaTest/`、`hashtableCreateTest/`、`hashtableValidateTest/`、`hashtableModifyTest/`、`hashtableQueryTest/`、`hashtableGrowTest/` |
| T-12 | cplat `libcplatTest/string_catalog/stringCatalogFilterSlotTest/` (`filter_slot.c`、`filter_describe.c`、`filter_source.c`。S-16 の後は 11 ファイル) | `string_catalog/` の `filterSlotTest/`、`filterDescribeTest/`、`filterSourceTest/`。テスト用のカタログの定義 (`filter_test_trace.jsonc`、`filter_test_mixed.jsonc`) と、`makepart.mk` の生成の手順は、それを使うディレクトリへ移す |
| T-13 | cplat `libcplatTest/string_catalog/stringCatalogFilterImageTest/` (`filter_compile.c`、`filter_image.c`。6 ファイル) | `string_catalog/` の `filterCompileTest/`、`filterImageTest/` |
| T-14 | cplat `test/src/benchIoFailureTest/` (`cmd/bench-io/bench_stdio.c`、`bench_mmap.c`。3 件) | `test/src/` の `benchStdioTest/`、`benchMmapTest/` |
| T-15 | porter `libporter/packetEmissionTest/` (5 本。10 件。4 本の `.inject.c` を使う) | 既存の `libporter/potrSendThreadTest/`、`potrHealthThreadTest/`、`threadRecvWindowTest/`、`potrRecvThreadTest/` と、新設の `libporter/potrTcpControlTest/` (`infra/potr_tcp_control.c`) |
| T-16 | string-catalog-sample `cmd/sampleFilterTest/` (6 本。5 ファイル、28 件) | `cmd/` の `sampleFilterFileTest/`、`sampleFilterShareTest/`、`sampleFilterShareRegionTest/`、`sampleFilterWarningTest/`、`sampleWorkerContextTest/`、`sampleWorkerTraceTest/` (`gen/sample_worker_trace.c`)。`sampleFilterTestSupport.h` は、複数のディレクトリが使う場合に親の `cmd/` へ移す |
| T-17 | string-catalog-sample `cmd/sampleFilterShareClockTest/` (`sample_filter_share_region.c`。1 件) | T-16 の `cmd/sampleFilterShareRegionTest/` へまとめる |
| T-18 | struct-meta `structMetaAccessTest/` (`access/access.c`、`access/path.c`。10 件) | `accessTest/`、`pathTest/` |

#### カバレッジ以外の目的で TEST_SRCS を使うテスト

cjson の `libcjsonTest/mockCjsonTest/`、lua の `libluaTest/mockLuaTest/`、sqlite の `libsqlite3Test/mockSqlite3Test/`、zlib の `libzlibTest/mockZlibTest/`、openssl の `mockOpensslTest/`、porter の `integration/porterCancelFailureTest/` は、「命名の規則」に加える例外に合うため、名前と形を変えません。いずれも `makepart.mk` に理由のコメントがあることを、着手時に確かめます。

#### 同じソースを対象にし、リンクの構成が異なるテスト

2 つのディレクトリを 1 つに統合し、リンクの構成を mock の側にそろえます。2 つの `.inject.c` と `.inject.h` は、統合先で 1 組にまとめます。

| ID | 変更前 | 変更後 |
| --- | --- | --- |
| T-19 | porter `cmd/porterTestOutputTest/` (24 件。`LIBS += porter mock_cplat mock_libc`) と `cmd/porterTestOutputTracerTest/` (1 件。`LIBS += mock_porter mock_cplat mock_libc`) | `cmd/porter-testTest/` (`TEST_SRCS` は `prod/src/cmd/porter-test/porter-test.c`。`LIBS += mock_porter mock_cplat mock_libc`)。`porterTestOutputTest` の 24 件のうち実際の porter の動作に頼る箇所を、`mock_porter` の期待値に書き換える |
| T-20 | struct-meta `structMetaIndexTest/` (9 件。`LIBS += cplat mock_libc`) と `structMetaIndexFailureTest/` (5 件。`LIBS += mock_cplat mock_libc`) | `indexTest/` (`TEST_SRCS` は `meta/index.c`。`LIBS += mock_cplat mock_libc`) |

`mock_cplat` は既定で実際の libcplat へ委ねるため、T-20 の `structMetaIndexTest` の 9 件は、本体を変えずに通る見込みです。`mock_porter` は実際の porter へ委ねないため、T-19 は期待値の書き換えを伴います。

#### 大文字の続く語を含むソースのテスト

| ID | 変更前 | 変更後 |
| --- | --- | --- |
| T-21 | cjson `cmd/cjsonTest/` (`TEST_SRCS` は `jsonc/cJSON_JSONC.c`。`cjsonTest.cc` (3) と `cjsonJsoncTest.cc` (9)) | `cmd/cjsonJsoncTest/` (新設。`TEST_SRCS` と `ADD_SRCS` といまの設定を引き継ぐ) へ `cjsonJsoncTest.cc` を移す。`cjsonTest.cc` は、ビルド済みライブラリの動作確認として、`TEST_SRCS` と `ADD_SRCS` を持たない `LIBS += cjson_app` の構成にし、`integration/cjsonIntegrationTest/cjsonIntegrationTest.cc` (スイート `cjsonIntegrationTest`) へ移す。`cmd/cjsonTest/` は廃止 |

`cJSON_JSONC.c` のディレクトリ名は、語ごとに先頭だけを大文字にし、ほかを小文字にした名前です。該当が 1 つだけのため、変換の規則は規範に加えません。

`cjsonTest.cc` の 3 件は、`cJSON.c` と `cJSON_Utils.c` の公開関数を呼び出し、`cJSON_JSONC.c` を試験していないため、JSONC のディレクトリへ移しません。外部由来のソースをカバレッジの集計に加えないため、`TEST_SRCS` に指定しません。

#### 移したテストのファイル名

| ID | 移すファイル | 移し先のファイル (スイート) |
| --- | --- | --- |
| T-15 | `packetEmissionTest/` のテスト | 既存の 4 ディレクトリでは `potrSendThreadPacketEmissionTest.cc`、`potrHealthThreadPacketEmissionTest.cc`、`threadRecvWindowPacketEmissionTest.cc`、`potrRecvThreadPacketEmissionTest.cc`。新設の `potrTcpControlTest/` は、ファイルが 1 本の場合は `potrTcpControlTest.cc` |
| T-17 | `sampleFilterShareClockTest.cc` (1) | `sampleFilterShareRegionTest/sampleFilterShareRegionClockTest.cc` |
| T-19 | `porterTestOutputTest.cc` (24)、`porterTestOutputTracerTest.cc` (1) | `porter-testTest/porter-testTest.cc` (`porter_testTest`)、`porter-testTracerTest.cc` (`porter_testTracerTest`) |
| T-20 | `structMetaIndexTest.cc` (9)、`structMetaIndexFailureTest.cc` (5) | `indexTest/indexTest.cc` (`indexTest`)、`indexFailureTest.cc` (`indexFailureTest`) |

T-02 から T-06 などで、`ADD_SRCS` へ移したことで失敗するテストを既存のディレクトリへ移す場合も、同じ規則で名前を決めます (例: `localTimeTest.cc` から `calendarTest/` へ移すテストは `calendarLocalTimeTest.cc`)。

1 本のソースを複数のディレクトリが `TEST_SRCS` に指定している 12 本は、再構成で解消します (cplat の `calendar.c`、`utc_time.c`、`timespan.c`、`sys_stat_format.c`、`sym_loader_dispose.c` は T-02 から T-06、porter の `potr_send_thread.c`、`potr_health_thread.c`、`potr_recv_thread.c`、`thread_recv_window.c` は T-15、string-catalog-sample の `sample_filter_share_region.c` は T-16 と T-17、`porter-test.c` は T-19、`index.c` は T-20)。

### TEST_SRCS を持たないテストの残り

`TEST_SRCS` を持たず `test/src/integration/` の外にある 11 ディレクトリのうち、R-42 と R-43 を除く 9 ディレクトリを、種類ごとに次のとおり扱います。

| 種類 | ディレクトリ |
| --- | --- |
| 種類 1: ビルド済みライブラリの動作確認 | cjson の `cmd/cjsonJsoncDynamicLoadTest/`、`cmd/cjsonIntegerTest/`、lua の `cmd/luaTest/`、sqlite の `cmd/sqliteTest/`、zlib の `cmd/zlibTest/` |
| 種類 2: ヘッダーだけの検査 | cplat の `libcplatTest/base/platformFeatureTest/` (`platform.h`)、`libcplatTest/sync/atomicTest/` (`atomic.h`) |
| 種類 3: mock の委譲の検査 | cplat の `libcplatTest/crt/parseMockTest/` |
| 種類 4: 公開 API 全件の契約の検査 | cplat の `libcplatTest/errorContractTest/` |

| 種類 | 扱い |
| --- | --- |
| 種類 1 | `test/src/integration/` へ移す (R-47 から R-51)。cjson の `cmd/cjsonTest/` も T-21 の後に同じ扱い |
| 種類 2 | 規範の例外 (ヘッダーだけの検査) として残す。ディレクトリ名をヘッダーのファイル名から導き、`platformFeatureTest/` を `platformTest/` に改名する (R-44)。`atomicTest/` は変えない |
| 種類 3 | 削除する (T-22) |
| 種類 4 | 規範の例外 (ライブラリ全体を対象とする検査) として残し、変えない |

| ID | 変更前 | 変更後 |
| --- | --- | --- |
| T-22 | cplat `libcplatTest/crt/parseMockTest/` (`parseMockTest.cc`、4 件。`LIBS += mock_cplat`) | 削除。`mock_cplat` の整数の解析の関数が実際の libcplat へ委ねることは、`mock_cplat` をリンクするほかのテストの既定の動作で確かめられる |

種類 2 と種類 4 の `makepart.mk` に、規範の例外である理由のコメントがあることを、着手時に確かめます。

### 分割

複数のスイートを持つファイルを、スイートごとのファイルへ分割します。分割の規則は次のとおりです。

- 新しいファイル名は、スイート名に `.cc` を付けた名前です。元のファイルと同じ名前のスイートは、元のファイルに残します。この割り当ては、規範の「テスト ファイル名とスイート名は一致させ、1 ファイルに 1 スイートのみを配置します」から一意に決まります。
- スイート名、テスト関数名、テストの本体、確認のタグは変えません (改名の表のスイート名の変更と、S-13、S-18 でファイル名の規則に合わせるスイート名の変更を除く)。
- 複数のスイートが共有するフィクスチャ、補助関数、型、サブ手順の定義は、同じテスト ディレクトリのヘッダーへ移し、各ファイルから相対パスで取り込みます。ヘッダーへ移すことは、サブ手順の入力が「対象ディレクトリのテスト ソース、相対パスで取り込む補助ヘッダー」に限られること (`framework/testfw/docs/test-subprocedures.md`) から決まります。ヘッダーの名前は `<元のファイル名のベース>Support.h` です (例: `potrSendThreadTestSupport.h`。確認項目 Q-017 の回答)。既存のヘッダー (`traceFileRegistryTest.h` など) は、そのまま使います。
- 複数のスイートが共有するファイル スコープの変数は、ヘッダーに `extern` の宣言を置き、定義は元のファイルと同じ名前の `.cc` に 1 つだけ置きます。分割の前と同じく、1 つの実行ファイルの中で 1 つの実体を共有するため、テストの動作は変わりません。
- 1 つのスイートだけが使う定義は、そのスイートのファイルに置きます。
- S-05 の分割後の 4 つのスイートとファイルの名前 (`potrAuthTest`、`potrAuthSuccessTest`、`potrAuthRejectionTest`、`potrAuthTransportTest`。改名の表の R-02) は、確認項目 Q-018 の回答によります。

- ディレクトリ内のすべての `.cc` がビルド対象のため、`makepart.mk` は変えません。

括弧の中はテストの件数です。

#### porter

パスは `app/porter/test/src/libporter/` からの相対パスです。

| ID | 分割するファイル (行数) | 分割後のファイル |
| --- | --- | --- |
| S-01 | `potrRecvThreadTest/potrRecvThreadTest.cc` (1092) | `potrRecvThreadTest.cc` (12)、`potrRecvThreadTcpDataTest.cc` (6) |
| S-02 | `potrSendQueueTest/potrSendQueueTest.cc` (709) | `potrSendQueueTest.cc` (19)、`potrSendQueueUninitializedTest.cc` (1) |
| S-03 | `potrSendThreadTest/potrSendThreadTest.cc` (2533) | `potrSendThreadTest.cc` (15)、`potrSendThreadTcpTest.cc` (12)、`potrSendThreadTcpBatchTest.cc` (10)、`potrSendThreadUdpBatchTest.cc` (12) |
| S-04 | `potrServiceOpenTest/potrServiceOpenTest.cc` (3458) | `potrServiceOpenTest.cc` (41)、`potrServiceOpenRawPathGroupTest.cc` (3)、`potrServiceOpenLongWaitTest.cc` (1) |
| S-05 | `auth_test/auth_test.cc` (1828。R-02 で改名) | `potrAuthTest/potrAuthTest.cc` (16)、`potrAuthSuccessTest.cc` (1)、`potrAuthRejectionTest.cc` (1)、`potrAuthTransportTest.cc` (7) |

S-05 は、`__FILE__` から `data/` のパスを求める補助関数 (26 行目) と、サブ手順 `auth_pair.open`、`auth_pair.exchange`、`auth_pair.cleanup` の定義を、共有のヘッダーへ移します。

#### cplat

パスは `app/cplat/test/src/` からの相対パスです。

| ID | 分割するファイル (行数) | 分割後のファイル | ビルドの対象 |
| --- | --- | --- | --- |
| S-06 | `libcplatTest/account/accountLsaWindowsTest/accountLsaWindowsTest.cc` (1043。R-45 で `accountLsaTest/accountLsaTest.cc` に改名) | `accountLsaTest.cc` (19)、`accountLsaLogonFailureTest.cc` (1) | Windows だけ |
| S-07 | `libcplatTest/account/accountTokenLinuxTest/accountTokenLinuxTest.cc` (837) | `accountTokenLinuxTest.cc` (22)、`accountTokenLinuxAllocationTest.cc` (1) | Linux だけ |
| S-08 | `libcplatTest/base/errorTest/errorTest.cc` (769) | `errorTest.cc` (18)、`errorResidualTest.cc` (1) | 両方 |
| S-09 | `libcplatTest/crt/stdioTempTest/stdioTempTest.cc` (927) | `stdioTempTest.cc` (18)、`stdioTempLongPathTest.cc` (1) | 両方 |
| S-10 | `libcplatTest/locale/uiLanguageTest/uiLanguageTest.cc` (677) | `uiLanguageTest.cc` (14)、`uiLanguageTagTest.cc` (6) | 両方 |
| S-11 | `libcplatTest/net/endpointTest/endpointTest.cc` (898) | `endpointTest.cc` (19)、`endpointResidualTest.cc` (1) | 両方 |
| S-12 | `libcplatTest/prompt/pinnedPromptTest/pinnedPromptTest.cc` (3026) | `pinnedPromptTest.cc` (43)、`pinnedPromptCompletionKeysTest.cc` (1)、`pinnedPromptCompletionWidthTest.cc` (1)、`pinnedPromptResizeTest.cc` (3) | 両方 |
| S-13 | `libcplatTest/prompt/promptEditTest/promptEditTest.cc` (1210) | `promptEditTest.cc` (39)、`promptEditUtf16Test.cc` (1。スイート `promptUtf16Test` を改名)、`promptEditEmojiWidthTest.cc` (1。スイート `promptEmojiWidthTest` を改名) | 両方 |
| S-14 | `libcplatTest/service/serviceLinuxTest/serviceLinuxTest.cc` (3621) | `serviceLinuxTest.cc` (14)、`serviceLinuxRunTest.cc` (35)、`serviceLinuxSessionTest.cc` (14) | Linux だけ |
| S-15 | `libcplatTest/service/serviceWindowsTest/serviceWindowsTest.cc` (1461) | `serviceWindowsTest.cc` (17)、`serviceWindowsSessionTest.cc` (10) | Windows だけ |
| S-16 | `libcplatTest/string_catalog/stringCatalogFilterSlotTest/stringCatalogFilterSourceTest.cc` (1293) | `stringCatalogFilterSourceTest.cc` (18)、`stringCatalogFilterLockedSourceTest.cc` (9) | 両方 |
| S-17 | `libcplatTest/trace/traceTest/traceTest.cc` (2795。R-27 で `tracerTest/tracerTest.cc` に改名) | `tracerTest.cc` (58)、`tracerResidualTest.cc` (1) | 両方 |
| S-18 | `integration/trace/etwSessionIntegrationTest/etwSessionIntegrationTest.cc` (590) | `etwSessionIntegrationTest.cc` (3)、`etwSessionIntegrationSubscribeTest.cc` (6。スイート `etwSessionIntegrationSubscribeTest`) | Windows だけ |
| S-19 | `libcplatTest/trace/trace_fileTest/traceFileCoverageTest.cc` (807。R-07 でディレクトリを改名) | `traceFileTest/traceFileCoverageTest.cc` (16)、`traceFileTest/traceFileResidualTest.cc` (1) | 両方 |

- S-16 の `stringCatalogFilterLockedSourceTest` は、`stringCatalogFilterSourceTest` のフィクスチャを継承しています (783 行目)。フィクスチャのクラスを共有のヘッダーへ移します。
- S-19 の `traceFileCoverageTest` は、既存の `traceFileRegistryTest.h` のフィクスチャを継承しています。
- S-17 は、R-27 の改名の後の `tracerTest/tracerTest.cc` (スイート `tracerTest` と `tracerResidualTest`) を、`tracerTest.cc` (58) と `tracerResidualTest.cc` (1) に分けます。
- S-10 (`uiLanguageTest`)、S-14 (`serviceLinuxTest`)、S-16 (`stringCatalogFilterSlotTest`) のディレクトリは、再構成の対象でもあります。分割は、再構成の前に行います。S-10 の `uiLanguageTagTest.cc` は T-07 で `locale/uiLanguageTagTest/` へ移し、S-14 と S-16 の分割後のファイルは、T-08 と T-12 の振り分けに従って移します。S-11 (`endpointTest`) は、OS ごとのソースの規則に合うため、移しません。
- 「Windows だけ」は、`makepart.mk` の `SKIP_BUILD = LINUX` (S-06、S-15) と、ファイル全体の `#if defined(PLATFORM_WINDOWS)` (S-18) によります。「Linux だけ」は `SKIP_BUILD = WINDOWS` によります。

#### ルートの app

| ID | 分割するファイル (行数) | 分割後のファイル |
| --- | --- | --- |
| S-20 | `app/process-orchestration-sample/test/src/integration/ipcIntegrationTest/ipcIntegrationTest.cc` (1042。R-15 と R-43 の後) | `ipcIntegrationTest.cc` (1)、`ipcIntegrationBackendTest.cc` (12)、`ipcIntegrationLinuxRawTest.cc` (3) |

### 改名、分割、再構成の作業の方法

- ディレクトリとファイルの移動は `mv` で行います。`git mv` はインデックスを書き換えるため使いません。
- 移動の前に、変更前の状態で対象のテスト ディレクトリの局所テストを実行し、テストの一覧と件数、各テストの `results.md` を、セッション用の一時ディレクトリへ保存します。受入条件の前後の比較に使います。
- 移動の後、変更前のディレクトリに残る未追跡の生成物 (`obj/`、`bin/`、`results/`) は、ディレクトリごと削除します。Windows 側の作業ツリーにも、同じディレクトリが残ります。Windows 側のセッションへの依頼に、削除の手順を含めます。
- 新しい `.cc` には clang-format を適用します。
- リポジトリごとに、改名、分割、再構成の 3 つのコミットに分け、この順に作ります。該当する変更がないリポジトリでは、そのコミットを作りません。どのコミットの時点でも、ビルドとテストが通る状態にします。コミットは統括が行います。
    - 改名のコミット: `TEST_SRCS` を変えない名前の変更と移動 (R-01 から R-61。R-19、R-42、R-43、R-47 から R-51 の `integration/` への移動と、`integration/makefile` の新設を含む)。
    - 分割のコミット: スイートごとのファイルへの分割 (S-01 から S-20)。
    - 再構成のコミット: ディレクトリの統合、分離、新設、`TEST_SRCS` の変更、テストの移動 (T-01 から T-21) と、テストの削除 (T-22)。T-21 の `cjsonTest.cc` の `integration/` への移動も、このコミットに含めます。

### 結合テストの待機の失敗の診断

対象は、`app/porter/test/src/integration/porterSendRecvTest/porterSendRecvTest.cc` です。`porter-test` を子プロセスとして起動する 85 か所と、`"受信待機中"` を待つ 23 か所は、すべてこのファイルにあります。

#### 補助関数

`app/porter/test/include/` に、新しいヘッダー `porter_child_process_test.h` を置きます。置き場所 (porter のテストの共通ヘッダーのディレクトリ) と関数名 (`waitForChildOutput`) は、合意した方式のとおりです。このディレクトリのヘッダーは用途ごとに分かれており (`config_test_helper.h`、`porter_handle_test.h`、`porter_test_trace.h` など)、既存の `porter_test_helper.h` は testfw のプロセス制御に依存しないため、子プロセスの補助は別のヘッダーにします。

```cpp
/**
 * 子プロセスの出力に pattern が現れるまで待つ。
 * 期限切れのときは、子プロセスの標準出力と標準エラーを失敗のメッセージに含めて返す。
 */
::testing::AssertionResult waitForChildOutput(AsyncProcessHandle &handle, const std::string &pattern,
                                              int timeout_ms);
```

- 成功のときは `AssertionSuccess()` を返します。
- 期限切れのときは、`AssertionFailure()` に、待ったパターン、期限、`getStdout()` と `getStderr()` の内容を含めて返します。
- 待機そのものは、testfw の `tryWaitForOutput()` に委ねます。

#### 置き換えと起動の引数

- `"受信待機中"` を待つ 23 か所の `tryWaitForOutput(<ハンドル>, "受信待機中", ...)` を、`waitForChildOutput(<ハンドル>, "受信待機中", ...)` に置き換えます。確認のタグの文は、関数名に合わせて直します。
- その待機の対象である受信側の起動のうち、`-l` を指定していないものに、`-l ERROR` を加えます (確認項目 Q-016 の回答)。`-l` を指定している起動 (1007 行目の `-l INFO` など) と、送信側の起動は変えません。
- `-l ERROR` でトレースの行が増えるため、子プロセスの出力を検査している既存の確認への影響を、着手時に確かめます。影響が見つかった場合は、作業を止めて、扱いを確認項目として追加します。

> [!NOTE]
> `porter-test` は、サービスを開けなかった場合に、ログ レベルによらず porter のエラーの名前を標準エラーへ出します (`porter-test.c` の `print_open_failure()`、1862 行目から)。ポートが使用中であるなどの OS のエラーはトレースにだけ出るため、`-l ERROR` を指定して、失敗の理由を子プロセスの出力に含めます。

### p7 の失敗の診断

対象は、`app/porter/prod/src/cmd/porter-bench/porter-bench.cc` の p7 の、登録のメッセージの送信と、接続・登録の完了の待機です (4079〜4126 行目)。いまは、どの失敗も 4122 行目の `[P7] stage=connect_or_register failed` の 1 行にまとめられています。

この 1 行を廃止し、失敗の種類ごとに次のメッセージを標準エラーへ出します。形式は、既存の `[P7] stage=open_server err=%d (%s)` (4054 行目) にそろえます。失敗の 4 つの種類は合意した区分のとおりで、`stage=` の名前は、その区分を既存の名前 (`open_server`、`open_client_<番号>`) と同じ小文字とアンダースコアの形で表したものです。

| 失敗の種類 | 条件 | メッセージ |
| --- | --- | --- |
| 送信の失敗 | `potr_service_send()` が `POTR_ERR_FULL` と `POTR_ERR_DISCONNECTED` 以外のエラーを返した | `[P7] stage=register_send client=<番号> err=<値> (<エラーの名前>)` |
| 送信の期限切れ | `POTR_ERR_FULL` または `POTR_ERR_DISCONNECTED` が続いたまま、共通の期限 (`kConnectRecvTimeout`、10 秒) を過ぎた | `[P7] stage=register_send_timeout client=<番号> last_err=<値> (<エラーの名前>)` |
| 接続の未完了 | 完了の待機が期限切れになり、`connected` でないクライアントがある | `[P7] stage=connect_incomplete pending=<該当のクライアントの数>/<クライアントの数>` |
| 登録の未完了 | 完了の待機が期限切れになり、全クライアントが `connected` で、`registered` でない、またはサーバー側でピアが接続済みでないクライアントがある | `[P7] stage=register_incomplete pending=<該当のクライアントの数>/<クライアントの数>` |

接続の未完了と登録の未完了では、条件を満たしていないクライアントごとに、次の 1 行を続けて出します。

```text
[P7]   client=<番号> connected=<0|1> registered=<0|1> server_peer_connected=<0|1>
```

- 値は、`P7ClientState` の `connected` と `registered`、および `ctx.connected_peers` に `peer_id` が含まれるかどうかから求めます。状態の読み取りは、`ctx.state_mtx` を保持して行います。
- 終了コード (1) と、失敗時に CSV を出力しない動作は変えません。
- `connect_or_register` の文字列は、スクリプト、テスト、正本文書のどこからも参照されていません (`git grep` で確認)。

### p7 の原因の調査

メッセージの分離の後、次の 5 つの並びを反復し、失敗率と、失敗時のメッセージを記録します。

| 並び | 内容 |
| --- | --- |
| 単独 | p7 を 1 回だけ起動する |
| p6 から p7 (同じポート) | p6 の終了の直後に、同じ `--port` で p7 を起動する |
| p6 から p7 (別のポート) | p6 の終了の直後に、別の `--port` で p7 を起動する |
| p7 から p7 (同じポート) | p7 の終了の直後に、同じ `--port` で p7 を起動する |
| p7 から p7 (別のポート) | p7 の終了の直後に、別の `--port` で p7 を起動する |

- 反復の 1 回は、並びの 1 組の起動 (単独は 1 回の起動、ほかは 2 回の起動) です。並びごとに 50 回、1 つの環境で 250 回行います (確認項目 Q-014 の回答)。
- `porter-bench` には `--cond` と `--port` だけを指定し、ほかのオプションは既定値にします (確認項目 Q-015 の回答)。「同じポート」は 2 回とも既定の 19000 を使い、「別のポート」は 2 回目に 19500 を指定します。19500 は、1 回目の起動が使うポート (基準ポート + 回 × 10。`--runs` の既定値 5 で 19000 から 19041) と重ならない値で、ほかの値を選んでも調査の結果に影響しないため、確認項目にしていません。
- 反復は、Linux (WSL) と Windows の両方で行います。Windows は、Windows 側のセッションへ依頼します。
- 記録する項目は、並び、回、終了コード、標準エラーの `[P7]` の行、CSV の生成の有無です。
- 待機を足すだけの変更で解消と判定しません。
- 原因を特定できた場合は、修正の内容を確認項目として追加します。再現しなかった場合は、診断を追加済みで再発待ちの状態で完了とし、その旨をこの案件の残課題一覧に記録します。
- 反復は CPU を取り合うため、ほかのビルドやテストと同時に実行しません。実行の時間帯は統括が調整します。

## 書き込み先のファイル

### testfw (サブモジュール framework/testfw)

| ファイル | 変更 |
| --- | --- |
| `docs/how-to-test.md` | 「ディレクトリ名を対象ソースに一致させる」と「テスト ファイルとスイート名を一致させる」への規則の追記 (ハイフンを含むソース、OS ごとに分けたソース、複数のファイルを持つディレクトリのファイル名の接頭辞と例の変更)、「TEST_SRCS を空にしない」の例外の改訂 (ライブラリ全体を対象とする検査とヘッダーだけの検査)、カバレッジ以外の目的で `TEST_SRCS` を使う例外の追記、161 行目の例のパスの `samplestaticTest/` への更新 |

testfw のコードは変えません。

### porter (サブモジュール app/porter)

| ファイル | 変更 |
| --- | --- |
| `test/src/integration/porterSendRecvTest/` の `tcp_allocation_failure_test.cc`、`handleConcurrencyTest.cc`、`nonblockingStopIntegrationTest.cc`、`pathGroupReportTest.cc`、`tcpMultipathTest.cc` | ファイルとスイートの改名 (R-01、R-61) |
| `test/src/libporter/auth_test/` (`auth_test.cc`、`data/`、`makefile`、`makepart.mk`、`.gitignore`) | ディレクトリの改名と分割 (R-02、S-05)。共有のヘッダーを新設 |
| `test/src/libporter/potr_peer_disconnect_test/`、`test/src/libporter/potr_service_send_test/` | ディレクトリとファイルの改名 (R-03、R-04) |
| `test/src/libporter/potrRecvThreadTest/`、`potrSendQueueTest/`、`potrSendThreadTest/`、`potrServiceOpenTest/` の `.cc` | 分割 (S-01 から S-04)。新しい `.cc` は 7 本。共有のヘッダーを新設 |
| `test/src/libporter/configListServiceIdsTest/`、`configValidateFileTest/`、`resultTest/`、`certificateOutputTest/`、`test/src/cmd/porterConfigCheckTest/` | ディレクトリとファイルの改名 (R-20 から R-24) |
| `test/src/libporter/packetEmissionTest/` (廃止)、`potrSendThreadTest/`、`potrHealthThreadTest/`、`threadRecvWindowTest/`、`potrRecvThreadTest/`、`potrTcpControlTest/` (新設) | 再構成 (T-15) |
| `test/src/cmd/porterTestOutputTest/`、`porterTestOutputTracerTest/` (廃止)、`test/src/cmd/porter-testTest/` (新設) | 再構成 (T-19)。`mock_porter` の期待値への書き換えを含む |
| `test/src/integration/certificateTest/certificate_test_support.h`、`bin/interop_matrix.py`、`bin_test/test_interop_matrix.py`、`docs/interop-test.md` | `auth_test/data` のパスの更新 |
| `test/include/porter_child_process_test.h` | 新設 (補助関数) |
| `test/src/integration/porterSendRecvTest/porterSendRecvTest.cc` | 待機の 23 か所の置き換えと、受信側の起動への `-l ERROR` の追加 |
| `prod/src/cmd/porter-bench/porter-bench.cc` | p7 の失敗のメッセージの分離 |

### cplat (サブモジュール app/cplat)

| ファイル | 変更 |
| --- | --- |
| `test/src/libcplatTest/trace/trace_etwTest/`、`trace_etw_sessionTest/`、`trace_fileTest/`、`trace_syslogTest/` | ディレクトリとファイルの改名 (R-05 から R-08) |
| 「分割」の cplat の表の 14 本と、同じディレクトリに新設する `.cc` (18 本) と共有のヘッダー | 分割 (S-06 から S-19) |
| `test/src/libcplatTest/service/serviceCommonTest/`、`test/syslogFdTest/`、`trace/traceTest/` | ディレクトリとファイルの改名 (R-25 から R-27) |
| 「再構成」の表の cplat の行 (T-01 から T-08、T-11 から T-14) の、変更、新設、廃止するディレクトリ | 再構成 |
| `test/src/cmd/bench-ioTest/makepart.mk` のコメント | T-14 で廃止する `benchIoFailureTest` の名前の更新 |
| `test/src/libcplatTest/base/platformFeatureTest/`、`account/accountLsaWindowsTest/` | ディレクトリとファイルの改名 (R-44、R-45) |
| `test/src/libcplatTest/crt/pathNameTest/`、`crt/stdioTest/`、`crt/stdlibTest/`、`crt/sysStatTest/`、`crt/unistdTest/`、`prompt/pinnedPromptTest/`、`runtime/memoryLockTest/`、`string_catalog/stringCatalogFormatTest/`、`string_catalog/stringCatalogRenderTest/` の `.cc` | ファイルとスイートの改名 (R-52 から R-60) |
| `test/src/libcplatTest/crt/parseMockTest/` | 削除 (T-22) |

cplat の `prod/`、`mock_cplat`、`exportTest` は変えません。

### zlib、cjson、lua、sqlite (サブモジュール app/zlib、app/cjson、app/lua、app/sqlite)

| ファイル | 変更 |
| --- | --- |
| zlib の `test/src/cmd/sampleTest/` | ディレクトリとファイルの改名 (R-28) |
| cjson の `test/src/cmd/cjsonTest/` (廃止)、`test/src/cmd/cjsonJsoncTest/` と `test/src/integration/cjsonIntegrationTest/` (新設) | 再構成 (T-21) |
| cjson の `test/src/cmd/cjsonJsoncDynamicLoadTest/`、`cmd/cjsonIntegerTest/`、lua の `test/src/cmd/luaTest/`、sqlite の `test/src/cmd/sqliteTest/`、zlib の `test/src/cmd/zlibTest/` | `test/src/integration/` への移動と改名 (R-47 から R-51)。zlib の `makepart.mk` にコメントを追記 |
| 4 つのリポジトリの `test/src/integration/makefile` | 新設 |
| lua と sqlite の `test/src/cmd/makefile` | 削除 (`cmd/` が空になるため) |
| cjson、lua、sqlite、zlib の `README.md` | テストのパスと名前の参照の更新 (R-47 から R-51、T-21) |

外部由来のソース (`prod/` 配下) は変えません。mock の試験 (`mockCjsonTest`、`mockLuaTest`、`mockSqlite3Test`、`mockZlibTest`、`mockOpensslTest`) は変えません。openssl は書き込み先に含みません。

### ルート

| ファイル | 変更 |
| --- | --- |
| `app/override-sample/test/src/libbase/libbase_lifecycleTest/` | ディレクトリとファイルの改名 (R-09) |
| `app/calc/test/src/cmd/shared-and-static-calcTest/shared-and-static-calcTest.cc`、`app/service-sample/test/src/cmd/service-sampleTest/service-sampleTest.cc` | スイート名の変更 (R-10、R-11) |
| `app/struct-meta/test/src/jsonDecodeTest/jsonDecodeTest.cc`、`jsonEncodeTest/jsonEncodeTest.cc`、`structMetaPatchTest/structMetaPatchTest.cc` | スイート名の変更 (R-12 から R-14) |
| `app/process-orchestration-sample/test/src/libprocess_orchestrationTest/ipcUnitTest/` (廃止)、`app/process-orchestration-sample/test/src/integration/ipcIntegrationTest/` (新設) | スイート名の変更、`integration/` への移動、分割 (R-15、R-43、S-20)。新しい `.cc` は 2 本 |
| `app/struct-meta/test/src/structMetaCatalogTest/` (廃止)、`app/struct-meta/test/src/integration/structMetaCatalogIntegrationTest/` (新設) | `integration/` への移動と改名 (R-42)。`integration/makefile` を新設 |
| `app/tutorial/test/src/param-test/` (`paramTest/` へ)、`app/tutorial/test/src/static-access/` (`samplestaticTest/` へ)、`app/tutorial/README.md` | 改名と参照の更新 (R-16、R-17) |
| `app/override-sample/test/src/cmd/override-sampleTest/`、`override-sampleIoTest/`、`app/override-sample/test/src/integration/` (新設) | 改名と移動 (R-19)。`integration/makefile` と `overrideSampleIntegrationTest/makepart.mk` を新設 |
| `app/calc/test/src/libcalcbaseTest/` の 4 ディレクトリ | ディレクトリとファイルの改名 (R-29 から R-32) |
| `app/string-catalog-sample/test/src/libsamplecatalog/contextTest/` | ディレクトリとファイルの改名 (R-33) |
| `app/struct-meta/test/src/` の 11 ディレクトリ (R-12 から R-14、R-34 から R-41)、`structMetaCatalogTest/makepart.mk` | ディレクトリとファイルの改名、コメントの更新 |
| `app/service-sample/test/src/cmd/service-sampleTest/`、`cmd/service-sample-implTest/` (新設) | 再構成 (T-09) |
| `app/string-catalog-sample/test/src/cmd/sampleMessagesTest/`、`sampleFilterTest/` (廃止)、`sampleFilterShareClockTest/` (廃止) と、`cmd/` に新設する 8 ディレクトリ | 再構成 (T-10、T-16、T-17) |
| `app/struct-meta/test/src/structMetaAccessTest/`、`structMetaIndexTest/`、`structMetaIndexFailureTest/` (いずれも廃止) と、新設する `accessTest/`、`pathTest/`、`indexTest/` | 再構成 (T-18、T-20) |
| `app/process-orchestration-sample/test/src/libprocess_orchestrationTest/ipcTransportPipeWindowsTest/` | ディレクトリとファイルの改名 (R-46) |
| `app/process-orchestration-sample/docs/verification-guide.md` | `ipcUnitTest`、`ipcTransportPipeWindowsTest`、`ipcTransportPipeWindowsProtectionTest` の参照の更新 (R-43、R-46) |
| `app/subfolder-sample/test/src/libsubfolder-sampleTest/subfolder-sampleTest/subfolder_a/`、`subfolder_b/` の `.cc` | ファイルの改名 (R-18) |
| `.vscode/c_cpp_properties.json` | 同期スクリプトによる更新 (R-17。T-12 で廃止する `stringCatalogFilterSlotTest` の探索パス) |
| `app/string-catalog-sample/test/src/cmd/string-catalog-filter-sampleTest/makepart.mk`、`app/struct-meta/test/src/structMetaCatalogIndexFailureTest/makepart.mk`、`app/struct-meta/test/src/structMetaBuildTest/makepart.mk` のコメント | 廃止、移動するディレクトリの名前の更新 (T-16、T-20、R-42) |
| サブモジュールの参照 (porter、cplat、testfw、zlib、cjson、lua、sqlite) | 各サブモジュールのコミットの後に更新 |

## 並行する案件との関係とコミットの順序

前提として、いまのイテレーション (`261205-makefw-windows-long-path`、`261205-blank-line-migration`) の完了とコミットの後に着手します。

### cplat

cplat への書き込みの順序は、次のとおりです。

1. `261204-managed-system`
2. この案件 (R-05 から R-08、R-25 から R-27、R-44、R-45、R-52 から R-60 の改名、S-06 から S-19 の分割、T-01 から T-08、T-11 から T-14、T-22 の再構成)
3. `261205-test-tag-placement` の cplat への適用
4. `261205-service-dispatcher-testfw-mock`
5. `261205-process-orchestration-sample-backlog-phase3` の `cplat_ipc` の新設
6. `261205-systemd-live-verification` の手順書

| 相手の案件 | 重なり | 扱い |
| --- | --- | --- |
| `261204-managed-system` | 相手は `test/src/libcplatTest/service/serviceLinuxTest/serviceLinuxTest.cc` にテストを追加し、既存のテストの期待値を変えます。この案件の分割 S-14 と再構成 T-08 の対象と同じファイルです。相手のそのほかの書き込み先 (`runtime/processTest/`、`exportTest`、`mock_cplat` など) は、この案件が改名・分割するファイルと重なりません | 相手を先にします。S-14 は、相手の `service_linux.c` の置き換えと `serviceLinuxTest` の更新のコミットの後の版を分割します。相手が追加したテストも、スイートごとの分割先へ振り分けます |
| `261205-test-tag-placement` | cplat のすべてのテスト ファイルのタグを移します。この案件の改名、分割、再構成の対象と重なります | この案件を先にします。タグの移動は、改名、分割、再構成の後のファイルに適用します |
| `261205-service-dispatcher-testfw-mock` | 相手が変えるのは `test/src/libcplatTest/win32/serviceApiTest/` で、この案件の対象ではありません。相手は `serviceWindowsTest` を変えず、回帰の確認だけを行います | ファイルの重なりはありません。相手の回帰の確認は、S-15 の分割の後の `serviceWindowsTest` (2 本) に対して行います |
| `261205-process-orchestration-sample-backlog-phase3` | 相手は `test/src/libcplat_ipcTest/` を新設します。この案件の対象と重なりません | 相手は、新しいテストを、明記した命名の規則で作ります |

### ルートの app のテスト

1. この案件 (R-09 から R-19、R-29 から R-43、R-46、S-20、T-09、T-10、T-16 から T-18、T-20)
2. `261205-test-tag-placement` のタグの一括の移動
3. `261205-process-orchestration-sample-backlog-phase3` (`ipcUnitTest` を含む IPC のテストの修正と、cplat への移設)

`ipcUnitTest.cc` は、この案件の修正 (R-15、R-43、S-20) を先に入れます。`261205-process-orchestration-sample-backlog-phase3` は、不具合の修正の段階も、cplat への移設の段階も、この案件のコミットの後の `integration/ipcIntegrationTest/` の 3 本 (`ipcIntegrationTest.cc`、`ipcIntegrationBackendTest.cc`、`ipcIntegrationLinuxRawTest.cc`) を編集し、移します。`ipcTransportPipeWindowsTest/` も、R-46 の改名の後の `ipcTransportPipeTest/` を移します。

### testfw

testfw への書き込みの順序は、(1) `261204-managed-system`、(2) この案件、(3) `261205-test-tag-placement`、(4) `261205-test-hang-and-bin-test-skip`、(5) `261205-service-dispatcher-testfw-mock` です。

この案件が変えるのは `docs/how-to-test.md` の「テストの構成単位」の節だけです。`261205-test-hang-and-bin-test-skip` は同じ文書の「個別のテストを行う方法」の節を変えるため、この案件を先にし、同時に編集しません。

### porter

porter のサブモジュールへ書き込む並行の案件は、ありません。porter の中では、改名 (R-01 から R-04、R-20 から R-24、R-61)、分割 (S-01 から S-05)、再構成 (T-15、T-19)、結合テストの診断、p7 の診断の順に進めます。`261205-test-tag-placement` の porter への適用は、この案件の porter のコミットの後です。

### 追加のサブモジュール (zlib、cjson、lua、sqlite)

案件 `261205-test-tag-placement` は、これらのサブモジュールのテスト ファイル (`mockCjsonTest.cc`、`cjsonJsoncTest.cc`、`mockZlibTest.cc` など) の確認のタグを移します。

cplat とルートの app と同じく、この案件の改名と再構成を先にします。案件 `261205-test-tag-placement` は、この案件のコミットの後のパス (cjson の `cmd/cjsonJsoncTest/cjsonJsoncTest.cc`、`integration/cjsonIntegrationTest/cjsonIntegrationTest.cc`、lua の `integration/luaIntegrationTest/luaIntegrationTest.cc` など) に対してタグを移します。openssl は、この案件では変えないため、順序の制約はありません。

### リポジトリの間の順序

testfw の `docs/how-to-test.md` の規則の追記を、各 app のテストの変更より先にコミットします。各 app の変更は、追記した規則に従うためです。app のリポジトリの間には、順序の制約はありません。改名、廃止するテスト ディレクトリの名前は、そのディレクトリの外から参照されておらず (R-19 と R-35 で更新する 2 つのコメント、再構成で更新するコメント、R-43、R-46 から R-51、T-21 で更新する文書を除く。いずれも同じリポジトリの中。ルートの `.vscode/c_cpp_properties.json` は同期スクリプトで更新)、porter の `integration/porterCancelFailureTest/` が参照する cplat のソースは、この案件で移動しないためです。

### Windows 側のセッション

Windows 側のセッションへの依頼は、この案件では 2 種類です (Windows だけでビルドされるテストの確認と、p7 の反復)。`261204-managed-system` などの依頼との順序は、統括が調整します。

## 知見の反映計画

| 反映先 | 内容 |
| --- | --- |
| `framework/testfw/docs/how-to-test.md` | テスト ファイル名とスイート名の規則 (lowerCamelCase で末尾に `Test`、複数のファイルを持つディレクトリではディレクトリ名の語幹で始める)、ハイフンを含むソースのテストの規則、OS ごとに分けたソースのテストの規則 (別々のディレクトリで試験する場合と組の片方しかない場合を含む)、「TEST_SRCS を空にしない」の例外 (ライブラリ全体を対象とする検査とヘッダーだけの検査)、カバレッジ以外の目的で `TEST_SRCS` を使う例外 |
| `app/porter/test/include/porter_child_process_test.h` の Doxygen コメント | 補助関数の契約 (期限切れのときに子プロセスの出力を失敗のメッセージに含めること) |
| `app/porter/prod/src/cmd/porter-bench/porter-bench.cc` のコメント | p7 の接続・登録の失敗の段階の区別 |
| `app/porter/docs/performance-measurement.md` | p7 の原因を特定できた場合に限り、連続した測定の注意点を追記。特定できなかった場合は反映しません |

分割で設ける共有のヘッダーの名前の付け方と、反復の結果の記録は、正本文書へ反映しません。反復の結果は、全体管理文書の反映と検証の記録に残します。

## 受入条件

| ID | 受入条件 | 検証の手段 |
| --- | --- | --- |
| AC-01 | `how-to-test.md` に、ファイル名とスイート名の規則 (複数のファイルを持つディレクトリの接頭辞と、改めた例を含む)、ハイフンを含むソースのテストの規則、OS ごとに分けたソースのテストの規則、「TEST_SRCS を空にしない」の 2 つの例外、カバレッジ以外の目的で `TEST_SRCS` を使う例外が記載され、161 行目の例のパス (`app/tutorial/test/src/samplestaticTest/`) が実在する | Linux の局所テスト (目視と `text_style_jp.py --dry-run`) |
| AC-02 | 全件の走査を再実行し、次の不適合が 0 件である。(1) 規則に合わないディレクトリ名、ファイル名、スイート名、(2) 複数のスイートを持つファイル、(3) ディレクトリ名が対象ソースのファイル名に対応しないディレクトリ、(4) `TEST_SRCS` が 2 本以上のディレクトリ、(5) 同じソースを `TEST_SRCS` に指定する複数のディレクトリ、(6) 複数のテスト ファイルを持つディレクトリで、ディレクトリ名の語幹で始まらないテスト ファイル、(7) `TEST_SRCS` を持たず `test/src/integration/` の外にあるディレクトリ。ハイフンを含むソースのテストと、OS ごとに分けたソースのテスト (同じ語幹の組と共通のソースを並べる `TEST_SRCS` は (4) に数えず、組を OS ごとに別々のディレクトリで試験する 14 ディレクトリの接尾辞を含む名前は (3) に数えない) は、明記した規則で判定する。カバレッジ以外の目的で `TEST_SRCS` を使う 6 ディレクトリは、明記した例外として (3) と (4) から除く。`test/src/integration/` の下のディレクトリは (3) から除く。規範の例外の `exportTest`、`errorContractTest` (ライブラリ全体を対象とする検査) と `atomicTest`、`platformTest` (ヘッダーだけの検査。ディレクトリ名はヘッダーのファイル名で判定) は (7) から除く。`paramTest` (R-16、対象ソースなし) と `subfolder-sampleTest` とその `subfolder_a`、`subfolder_b` (R-18、単一の対象ソースなし) は除く | Linux の局所テスト (走査のスクリプト) |
| AC-03 | 改名、分割、再構成の対象のテスト ディレクトリごとに、変更の前後で、スイート名とテスト関数名の組の一覧が一致する (スイート名は改名の対応表と、再構成の振り分けの対応表で読み替える)。再構成では、元のディレクトリと移し先のディレクトリの全体で比べる。Windows だけでビルドされるファイルも、ソースの走査で比較する | Linux の局所テスト (ソースの走査) |
| AC-04 | Linux でビルドされる対象のテスト ディレクトリごとに (再構成では、元のディレクトリと移し先のディレクトリの全体で)、変更の前後で、実行されたテストの件数と結果 (成功、スキップ) が一致する | Linux の局所テスト |
| AC-05 | Linux でビルドされる対象のテストごとに、`results.md` のテスト項目 (概要、状態、手順、確認の内容と件数) が、変更の前後で一致する (スイート名、ファイル名、行番号の差を除く) | Linux の局所テスト |
| AC-06 | 旧い名前 (`auth_test`、`trace_fileTest`、`static-access`、`structMetaBuildTest`、`structMetaSampleIoTest`、`ipcUnitTest`、`luaTest` など、改名の表の変更前の名前と、再構成で廃止、削除したディレクトリの名前) への参照が、Git 管理下のコード、設定、正本文書 (README を含む) に残っていない | Linux の局所テスト (`git grep`) |
| AC-07 | porter、cplat、zlib、cjson、lua、sqlite、および変更したルートの app (override-sample、calc、service-sample、string-catalog-sample、struct-meta、process-orchestration-sample、tutorial、subfolder-sample) の、対象のテスト ディレクトリの局所ビルドと局所テストが成功し、内容のある `.warn` がない。`integration/` を新設した app と、`cmd/` を削除した lua と sqlite は、`test/` からの局所テストで、移したテストが実行されることを確かめる | Linux の局所テスト |
| AC-08 | `app/porter/bin_test/test_interop_matrix.py` が成功する | Linux の局所テスト |
| AC-09 | `sync_c_cpp_properties.sh --check` が成功する | Linux の局所テスト |
| AC-10 | Windows だけでビルドされる、または Windows だけで試験される 6 つのテスト ディレクトリ (`accountLsaTest` (R-45)、`serviceWindowsTest`、`etwSessionIntegrationTest`、`traceEtwTest`、`traceEtwSessionTest`、`ipcTransportPipeTest` (R-46)) のビルドとテストが成功し、テストの件数が変更の前と一致し、内容のある `.warn` がない | Windows 側のセッションへの依頼 |
| AC-11 | Windows のジョブで、変更したすべてのテストのビルドとテストが成功する | CI |
| AC-12 | Windows 以外のジョブもすべて成功し、警告のまとめと注釈に、この案件に起因する警告がない | CI |
| AC-13 | 待ち受けに失敗する条件 (受信側のポートを先に占有する) で結合テストを実行すると、失敗のメッセージに、子プロセスの標準出力、標準エラー、OS のエラーを含むトレースの行が出る。確認の後、条件を元に戻す | Linux の局所テスト (一時的な条件での実行) |
| AC-14 | `porterSendRecvTest` の全テストが、変更の前と同じ件数で成功する | Linux の局所テスト、CI |
| AC-15 | `porter-bench.cc` に `connect_or_register` の文字列が残っておらず、4 種類のメッセージの分岐がある。`porter-bench` のビルドが Linux と Windows で成功する | Linux の局所テスト、CI |
| AC-16 | p7 の単独の起動が、変更の前と同じく成功し、CSV が生成される | Linux の局所テスト、Windows 側のセッションへの依頼 |
| AC-17 | 5 つの並びを各 50 回 (環境ごとに 250 回) 反復した結果 (並び、回、終了コード、`[P7]` の行、CSV の有無) が、Linux と Windows のそれぞれについて、全体管理文書に記録されている | Linux の局所テスト、Windows 側のセッションへの依頼 |
| AC-18 | p7 の原因を特定できた場合は確認項目が追加され、再現しなかった場合は残課題一覧に再発待ちの項目が記録されている | 文書の確認 |
| AC-19 | 新設と変更の `.cc` と `.h` に clang-format の差分がなく、`text_style_jp.py --mode cpp --dry-run` に指摘がない | Linux の局所テスト |
| AC-20 | 変更した Markdown (`how-to-test.md`、`interop-test.md`、tutorial の `README.md` 3 本、cjson、lua、sqlite、zlib の `README.md`、process-orchestration-sample の `verification-guide.md`) の `text_style_jp.py --dry-run` に指摘がない | Linux の局所テスト |

AC-07 の局所テストは、対象のテスト ディレクトリと、その依存先のライブラリに限ります。cplat の全体テストは CI に任せます。

再構成で新設するディレクトリに、Windows だけでビルドされるものはありません (T-08 の `serviceLinuxEventsTest` は Linux だけ)。

AC-04 の件数の比較では、T-22 で削除する `parseMockTest` の 4 件を除きます。

## 未確認の事項

- 走査は正規表現によるものです。マクロで包んだスイートの定義は検出できません。着手時に、テストの実行の結果のスイート名の一覧と照合します。
- 分割で共有のヘッダーへ移す定義の範囲 (フィクスチャ、補助関数、無名の名前空間の変数) は、ファイルごとに着手時に確定します。ファイル スコープの `static` 変数を複数のスイートが共有している箇所の有無は、確かめていません。
- `results.md` に、ソースのファイル名や行番号がどの形で含まれるかは確かめていません。AC-05 の比較で除く差分は、着手時に確定します。
- 起動に `-l` を指定しているのが 85 か所のうち 5 か所という値は、`"-l"` の文字列の検索で確かめました。受信側の起動のうち `-l ERROR` を加える箇所の数と、`-l ERROR` が既存の出力の確認に与える影響は、確かめていません。
- p7 の 1 回の所要時間と、反復の全体の所要時間は確かめていません。1 回の起動の打ち切り時間は、回ごとに既定の 60 秒 (`--run-timeout-s`) です。着手時に数回を実行して所要時間を見積もり、Windows 側のセッションへの依頼に含めます。
- 過去に p7 が失敗したときのオプションとポートは、記録が見つかりません。
- `261204-managed-system` のコミットの後の `serviceLinuxTest.cc` の行数、スイートごとのテストの件数は、分割 S-14 の着手の時点で数え直します。この文書の S-14 の件数は、相手の変更の前の値です。
- 改名するスイート名 (`addTest`、`printTest` など) を、CI の設定やスクリプトが gtest のフィルターで参照していないことは、確かめていません。ディレクトリ名は `git grep` で確かめました。着手時に、変更前のスイート名で `git grep` を行います。
- `app/tutorial/` と `app/subfolder-sample/` のテストを、`app/general/docs/testing-tutorial.md` などの正本文書がファイル名で参照していないことは、`param-test` と `static-access` の文字列の検索で確かめました。スイート名やテスト関数名での参照は、確かめていません。
- 再構成 (T-01 から T-21) の移し先のディレクトリで、元のディレクトリの `makepart.mk` の設定 (`INCDIR`、`LIBS`、`ADD_SRCS`、mock の指定) のうち、どれが要るかは着手時に確定します。各テストの mock の期待値が、移した後の `TEST_SRCS` の組み合わせでも成り立つかは、確かめていません。
- T-19 の `mock_porter` の期待値への書き換えで、`porterTestOutputTest` と `porterTestOutputTracerTest` のテストの確認の内容を、そのまま保てるかは確かめていません。
- `app/string-catalog-sample/docs/trace-filter-poc.md` と、`string-catalog-filter-migration-design.md` が、廃止する `sampleFilterTest`、`stringCatalogFilterSlotTest`、`stringCatalogFilterImageTest` を名前で参照しています。いずれも作業の時点の記録を記載した節で、更新の要否は着手時に確かめます。cjson の `docs/integer-extension-design.md` の 159 行目も `test/src/cmd/cjsonIntegerTest/` を参照しています。作業の記録の表で、更新の要否は着手時に確かめます。
- Windows の作業ツリーに残る、変更前のディレクトリの未追跡の生成物が、ビルドに影響しないことは確かめていません。porter には、Git 管理外の `test/src/libporter/potr_send_test/` (`obj/` だけ) が残っており、いまのビルドは成功しています。
