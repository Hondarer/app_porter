<!--
生成元: agree-before-implement スキル
文書種別: 最終仕様 (design)
最終更新日時: 2026-12-19 22:23:34 JST
最終更新エージェント: claude code (Opus 5.5、セッション c-mod-main-wsl)
稼働 OS: Linux (WSL)
上流文書: `261219-porter-test-layout-overview.md`、`261219-porter-test-layout-discussion.md`、`261219-porter-test-layout-lightadr.md` (削除されている場合があります)
再開手順: 作業前に agree-before-implement スキル (`SKILL.md`) を読み込んでください (正規のスキル配置先に見つからない場合は、ワークスペースや環境内のパスから探索してください)。上流の `overview.md` がある場合はそこから進行位置を確認し、なければ単体の最終仕様として扱います。
-->

# 261219 porter テスト配置の整理 最終仕様

## 各テストを試験対象のソースのディレクトリに置く

テストは、試験対象のソース 1 本につきテスト ディレクトリ 1 つに置きます。1 本のソースを、2 つ以上のディレクトリが `TEST_SRCS` に指定しない状態にします。前のテストの再構成で、この規則から移し先が決まらずに残ったテストを、次の原則で振り分けます。対象は porter、cplat、string-catalog-sample、struct-meta、testfw のテストと、表記の指摘が残る 4 ファイルです。

- テストは、主な確認点 (テスト名と確認の内容) のソースのディレクトリへ移します。
- 移した結果、別のソースで計測から外れる行 (そのテストだけが実行していた行) は、そのソースのディレクトリに、その行を通す補足のテストを足して補います。
- 2 本のソースの override や inject に同時に頼るテストは、ソースごとの確認に分割します。もう一方のソースが作る状態は、代替の実装 (fake) で再現します。代替の実装は、置き換えた疑似の値を実際の OS に渡さない構成にします。
- テストのないソースや内部の関数だけのソースには、最小限のテストを足して、そのソースのディレクトリを設けます。内部のヘッダーの関数は外部リンケージのため、inject なしで直接呼べます。
- 既存のテストの確認の内容は変えません。分割したテストは、元の確認を分けた各部分を、それぞれ確かめます。

> [!IMPORTANT]
> 分割や代替の実装が実装の段階で成り立たないと分かった項目は、そのディレクトリの作業を止めて確認します。元の構成を残し、変更前と一致することを確かめてから止めます。

複数のテストで使う補助の C ソース (`*.inject.c` ではない通常のソース) は、親のディレクトリの補助の場所に 1 部を置き、各テストの `ADD_SRCS` から参照します。生成物 (カタログなど) は 1 か所で生成し、並列の make で生成が競合しない構成にします。共有のヘッダーは親のディレクトリに置き、`INCDIR` で参照します。inject の組 (`.inject.c` と `.inject.h`) は、試験対象のソースのディレクトリに 1 組だけ置きます。

## 実施の時期と順序

porter の 2 項目 (`packetEmissionTest/` の振り分けと `porter-testTest/` の新設) は、porter サービス再編成のフェーズ 1 の前に行います。再編成の各フェーズのテストの追加と変更は、振り分けた後のディレクトリに入ります。`mock_porter` の公開 API の 3 関数は現行の引数で作り、再編成のフェーズ 2 で公開 API と同じ変更で引数を直します。

ほかの項目は、porter の 2 項目と並行してかまいません。cplat のテストの移動は、cplat の `mock_cplat` と利用側のビルドに影響しないことを確かめてから行います。同じ対象と依存先の make は直列に行います。

## porter のテスト

### packetEmissionTest の振り分け

`app/porter/test/src/libporter/packetEmissionTest/` を廃止し、10 件を次のとおり移します。各 `.inject.c` と `.inject.h` は、移し先の 1 組にまとめます。

Table: packetEmissionTest の移し先

| テスト | 移し先 |
|---|---|
| 1 本のソースだけを試験する 4 件 | `potrRecvThreadTest/` (2 件)、`potrHealthThreadTest/` (1 件)、`potrSendThreadTest/` (1 件) |
| `udp_paths_ping_and_retransmissions_are_sealed_independently`、`selected_data_paths_and_all_control_paths` | 分割し、`potr_send_thread.c` の分を `potrSendThreadTest/`、`thread_recv_window.c` の分を `threadRecvWindowTest/` へ |
| `tcp_locks_cover_sealing_and_writing_on_each_path` | 分割し、`potr_send_thread.c` の分を `potrSendThreadTest/`、`potr_tcp_control.c` の分を新設の `potrTcpControlTest/` へ |
| `piggyback_dispatch_accepts_only_adopted_session_data`、`ping_adoption_triggers_initial_flow_control_notification`、`udp_interrupt_ping_wake_targets_both_bidirectional_types` | 新設の `threadRecvDispatchTest/` (`thread_recv_dispatch.c` を `TEST_SRCS` に指定) |

分割で失われる、2 本のソースをまたぐ送出通番の連続の確認は、各ソースのテストで、共有の送信セッションの続き (前の採番の次の値) から採番することを確かめる形に置き換えます。

### porter-testTest の新設

create-mock スキルで、`mock_porter` に `potr_service_open_from_config`、`potr_service_get_type`、`potr_service_send`、`potr_err_name` の mock を加えます。`cmd/porterTestOutputTest/` と `cmd/porterTestOutputTracerTest/` を `cmd/porter-testTest/` にまとめ、実際の porter に頼る 6 件 (`do_open` 系 4 件、`do_close_reports_close_failure`、`main_reports_close_failure_at_exit`) を、mock の期待値で書き換えます。mock のヘッダーを変えたら、`mock_porter` を make してから利用側のテストを実行します。

## サンプルと struct-meta のテスト

以下のディレクトリは `app/string-catalog-sample/test/src/cmd/` 配下です。

Table: string-catalog-sample と struct-meta の移し先

| 項目 | 振り分け |
|---|---|
| T-10 (`sampleMessagesTest/`) | `second_catalog_is_consistent` を新設の `sampleMetricsTest/` へ移し、残り 7 件は残します。新設の `sampleTraceTest/` には、`sample_trace.c` のカタログの整合性の検査を 1 件足します |
| T-16 (`sampleFilterTest/`) | file の 6 件を `sampleFilterFileTest/`、warning の 4 件を `sampleFilterWarningTest/`、通番の 1 件を `sampleWorkerContextTest/`、出力の 4 件を `sampleWorkerTraceTest/` へ移します。share の 14 件のうち、領域のサイズ条件、ロック、解錠の失敗を確かめる 4 件 (471、492、520、558 行) を `sampleFilterShareRegionTest/`、残り 10 件を `sampleFilterShareTest/` へ置きます。`sampleFilterShareTest/` には、サイズ不足と解錠失敗の分岐を通す補足のテストを足します。`sampleFilterTestSupport.h` は親の `cmd/` へ移します |
| T-17 (`sampleFilterShareClockTest/`) | `sampleFilterShareRegionTest/sampleFilterShareRegionClockTest.cc` に統合します |
| T-18 (`app/struct-meta/test/src/structMetaAccessTest/`) | 検索の 6 件を `accessTest/`、パスの解決の 1 件を `pathTest/` へ移します。`rejects_duplicate_descriptor_attributes` は新設の `validateTest/` (`meta/validate.c`) へ移します。検証とパスの解決の両方を確かめる 2 件 (221、280 行) は `pathTest/` に置き、外れる検証の行は `validateTest/` の補足のテストで補います |

行番号は、調査の時点の元のファイルの行です。

## cplat のテスト

以下のディレクトリは `app/cplat/test/src/libcplatTest/` 配下です。

Table: cplat の移し先

| 項目 | 振り分け |
|---|---|
| T-01 (`net/socketTest/`) | 監視の 32 件と `wait_cancel_create_propagates_startup_result` の 33 件を `net/socketWatchTest/` へ移します。共通の処理とサブ手順は `net/socketTestSupport.h` に置きます。Windows の WSAStartup の失敗は、`socketWatchTest/` では startup の戻り値を制御する代替の実装で再現し、実際の WSAStartup の呼び出しの確認は `socketTest/` に残します |
| T-02 (`clock/localTimeTest/`) | 重複時刻、欠落時刻、地域データ、将来の規則などを確かめる 7 件を新設の `clock/clockLocalRulesTest/` へ移し、19 件は残します。外れる行は、それぞれのディレクトリの補足のテストで補います。7 件は Linux 限定のため、Windows の規則の補足のテストを足します |
| T-05、T-06 (`runtime/symLoaderInitTest/`、`symLoaderResolveTest/`) | 3 件の初回の失敗と保持は Init と Resolve に残し、保持の状態からの再解放を `symLoaderDisposeTest/` に分けます。保持の状態は代替の実装で再現し、疑似のハンドルを実際の OS に渡しません |
| T-08 (`service/serviceLinuxTest/`) | events の inject の一式を新設の `service/serviceLinuxEventsTest/` へ移し、セッションと抑止ロックの 27 件とイベント処理の開始と停止を移します。`service_linux.c` の 16 件は残し、初期化だけに依存するフィクスチャを分けます。起動の失敗、通知、再読込、監視のタイマーの群 (調査の時点で 22 件) は、主な確認点で振り分け、相手のソースの状態は代替の実装で制御します。外れる行は補足のテストで補います |
| T-11 (`hashtable/hashtableTest/`) | 17 ファイル 179 件を、確かめる操作ごとに Create、Layout、Modify、Query、Grow、Validate、Key、Arena の各ディレクトリへ振り分けます。Key と Arena には、内部のヘッダーから直接呼ぶテストを足します。`hashtable_inject.c` は親の補助の場所に 1 部を置きます |
| T-12 (`string_catalog/stringCatalogFilterSlotTest/`) | 11 ファイル 121 件を、`filterSlotTest/`、`filterDescribeTest/`、`filterSourceTest/` へ振り分けます。生成した API (`gen/filter_test_trace.c`) の検査は新設の `filterTestTraceTest/` に足し、TraceOutput の 7 件のうちスロットとの接続を確かめる分は `filterSlotTest/` に置きます。補助のソース 2 本、カタログの定義、生成の規則は親で共有し、生成は 1 か所で行います |

各テストの振り分けの根拠 (試験している関数、そのテストだけが実行する行の数) は、着手の時点のソースとカバレッジで確かめ直します。調査の時点と異なり、原則から移し先が決まらない場合は、そのディレクトリの作業を止めて確認します。

## testfw のテスト

- `framework/testfw/test/src/exportCheckTest/` と `testPortTest/` は `test/src/integration/` へ移し、実際のライブラリに対する検査と独自の main を保ちます。
- `mockSystemdTest/` と `mockInstanceTest/` は今の名前のまま、`makepart.mk` に例外の理由 (mock の検査のための補助のソース、ヘッダーだけの実装) を書き、`framework/testfw/docs/how-to-test.md` の例外の説明に例として加えます。

## 表記の指摘

`app/cplat/test/src/libcplatTest/crt/sysStatTest/sysStatMakedirsTest.cc`、`app/porter/test/src/cmd/porter-config-checkTest/porter-config-checkTest.cc`、`app/porter/test/src/libporter/potrAuthTest/potrAuthTest.cc`、`app/cplat/test/src/libcplatTest/prompt/pinnedPromptTest/pinnedPromptTest.cc` を、`text_style_jp.py --mode cpp` で直します (`--dry-run` の後に `--in-place`)。移動するファイルにほかの表記の指摘があれば、移すときに直します。

## 検証の方法と受入条件

各ディレクトリの変更ごとに、変更を含む最も狭いディレクトリで Linux の `make` と `make test` を行い、`.warn` を確かめます。Windows の確認は Windows 側のセッションに依頼し、両 OS で成功した結果をそろえます。最後に CI で両 OS を確かめます。

Table: 受入条件

| ID | 確認方法 | 合格条件 |
|---|---|---|
| AC-01 | 変更したテスト ディレクトリごとに、Linux と Windows で `make test` を行います | 全件が成功し、`.warn` に新しい警告がありません |
| AC-02 | 元のディレクトリと移し先の全体で、変更の前後のスイート名とテスト関数名の組の一覧を比べます | 分割と新設の対応表で読み替えると一致します。足したテスト (補足のテスト、新設のディレクトリのテスト) は、対応表に列挙した分だけです |
| AC-03 | Linux で、移した各テストの `results.md` のテスト項目を比べます | 分割していないテストは、概要、状態、手順、確認の内容と件数が一致します (スイート名、ファイル名、行番号の差を除く)。分割したテストは、元の確認が分割した先のいずれかにあります |
| AC-04 | Linux で、対象のソースごとに、変更の前後の実行された行の集合を比べます (`*.c.gcov.md`) | どのソースでも、変更の後の集合が変更の前の集合を含みます |
| AC-05 | 全テスト ディレクトリの `TEST_SRCS` を走査します | 1 本のソースを 2 つ以上のディレクトリが指定せず、規則の例外は `how-to-test.md` の例外の説明と一致します |
| AC-06 | `cmd/porter-testTest/` を、`mock_porter` を make してから実行します | 6 件を含む全件が、mock の期待値で成功します |
| AC-07 | 表記の指摘の 4 ファイルに `text_style_jp.py --mode cpp --dry-run` を行い、エビデンスの差分を見ます | 指摘が 0 件で、エビデンスの差分は表記だけです |
| AC-08 | CI (Linux、Windows) を実行します | 成功し、警告のまとめに新しい警告がありません |

## 永続的知見の反映先

Table: 反映先

| 反映先 | 反映内容 |
|---|---|
| `framework/testfw/docs/how-to-test.md` | 主な確認点で振り分け、外れる行を補足のテストで補う原則、複数のソースに頼るテストの分割と代替の実装、補助のソースと生成物を親で共有する方法、例外の例 (`mockSystemdTest`、`mockInstanceTest`) |
| 移し先の各 `makepart.mk` | 補助のソースを `ADD_SRCS` で参照する理由と、代替の実装の役割をコメントに残します |
