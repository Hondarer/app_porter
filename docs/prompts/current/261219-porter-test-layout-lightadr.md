<!--
生成元: agree-before-implement スキル
文書種別: 簡易 ADR (lightadr)
最終更新日時: 2026-12-21 03:23:05 JST
最終更新エージェント: claude code (Opus 5.5、セッション c-mod-main-wsl)
稼働 OS: Linux (WSL)
上流文書: `261219-porter-test-layout-overview.md`、`261219-porter-test-layout-discussion.md` (削除されている場合があります)
再開手順: 作業前に agree-before-implement スキル (`SKILL.md`) を読み込んでください (正規のスキル配置先に見つからない場合は、ワークスペースや環境内のパスから探索してください)。上流の `overview.md` がある場合はそこから進行位置を確認し、なければ単体の決定事項の記録として扱います。
-->

# 261219 porter テスト配置の整理 簡易 ADR

この文書は、検討で得られた事実、ユーザーの選択とコメント、および現時点で有効な決定事項をまとめた簡易 ADR (Architectural Decision Record) です。

## 決定事項一覧

| 決定 ID | 題名 | 最終更新日 | 源泉 |
| --- | --- | --- | --- |
| [LADR-001](#ladr-001-実施の時期) | 実施の時期 | 2026-12-19 | [Q-001](261219-porter-test-layout-discussion.md#q-001-実施の時期) |
| [LADR-002](#ladr-002-2-本のソースをまたぐテストの分割) | 2 本のソースをまたぐテストの分割 | 2026-12-19 | [Q-002](261219-porter-test-layout-discussion.md#q-002-2-本のソースの関数を同時に使うテストの扱い)、[Q-003](261219-porter-test-layout-discussion.md#q-003-分割で失われるソースをまたぐ確認の置き換え) |
| [LADR-003](#ladr-003-porter-testc-のテストの-mock) | porter-test.c のテストの mock | 2026-12-19 | [Q-004](261219-porter-test-layout-discussion.md#q-004-porter-testc-のテストで使う-porter-の関数の置き換え) |
| [LADR-004](#ladr-004-扱う残課題の範囲) | 扱う残課題の範囲 | 2026-12-19 | [Q-005](261219-porter-test-layout-discussion.md#q-005-この案件で扱う残課題の範囲) |
| [LADR-005](#ladr-005-規則で決まらないテストの振り分けの原則) | 規則で決まらないテストの振り分けの原則 | 2026-12-19 | [Q-006](261219-porter-test-layout-discussion.md#q-006-複数のソースに固有の行がある場合の振り分け)、[Q-007](261219-porter-test-layout-discussion.md#q-007-複数の置き換えや内部の状態が要るテストの扱い)、[Q-008](261219-porter-test-layout-discussion.md#q-008-試験されていないソースのテストの追加) |
| [LADR-006](#ladr-006-補助のソースと生成物の置き場所) | 補助のソースと生成物の置き場所 | 2026-12-19 | [Q-009](261219-porter-test-layout-discussion.md#q-009-複数のテストで使う補助のソースと生成物の置き場所) |
| [LADR-007](#ladr-007-testfw-のテスト-ディレクトリの例外) | testfw のテスト ディレクトリの例外 | 2026-12-19 | [Q-010](261219-porter-test-layout-discussion.md#q-010-testfw-の黒箱のテストの扱い) |

## LADR-001 実施の時期

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

261205 の残課題 BL-001 と BL-002 の対象のソースと API は、porter サービス再編成 (261219) で大きく変わります。振り分けをいつ行うかを決める必要がありました。

### 得られた事実

- 再編成は `potr_send_thread.c`、`thread_recv_window.c`、`thread_recv_dispatch.c` と、`potr_service_open_from_config`、`potr_service_send` の引数を変えます (`261219-porter-service-reorganization-design.md`)。
- `packetEmissionTest/` の 10 件は、これらのソースの `static` 関数を使います。

### 決定

- 振り分けと `mock_porter` の公開 API の 3 関数の追加を、porter サービス再編成のフェーズ 1 の前に行います。
- `mock_porter` の 3 関数は現行の引数で作り、再編成のフェーズ 2 で引数を直します。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 21:27 | [Q-001](261219-porter-test-layout-discussion.md#q-001-実施の時期) | A | なし | 再編成のフェーズ 1 の前に行う |
| 2026-12-21 06:22 | [Q-011](261219-porter-test-layout-discussion.md#q-011-mock_porter-に加える関数の数の決定の改め) | A | なし (対話での回答) | `potr_err_name` は `porter-test.c` の static 関数で公開 API ではないため、mock は公開 API の 3 関数に改める |

## LADR-002 2 本のソースをまたぐテストの分割

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

`packetEmissionTest/` の 3 件は 2 本のソースの `static` 関数を同時に使い、試験対象のソース 1 本にテスト ディレクトリ 1 つの規則で移し先が決まりませんでした。

### 得られた事実

- 対象は `udp_paths_ping_and_retransmissions_are_sealed_independently`、`selected_data_paths_and_all_control_paths`、`tcp_locks_cover_sealing_and_writing_on_each_path` です (`261205-porter-test-diagnostics-backlog.md` の BL-001)。

### 決定

- 3 件はソースごとのテストに分割し、`potr_send_thread.c` の分を `potrSendThreadTest/`、`thread_recv_window.c` の分を `threadRecvWindowTest/`、`potr_tcp_control.c` の分を新設の `potrTcpControlTest/` へ置きます。
- 分割で失われる 2 本のソースをまたぐ確認は、各ソースのテストで、共有の送信セッションの続きから採番することを確かめる形に置き換えます。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 21:27 | [Q-002](261219-porter-test-layout-discussion.md#q-002-2-本のソースの関数を同時に使うテストの扱い) | A | なし | ソースごとに分割 |
| 2026-12-19 21:27 | [Q-003](261219-porter-test-layout-discussion.md#q-003-分割で失われるソースをまたぐ確認の置き換え) | A | なし | 共有の送信セッションの続きからの採番を各テストで確かめる |

## LADR-003 porter-test.c のテストの mock

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

`porter-test.c` のテストを `porter-testTest/` にまとめるには、`porter-test.c` が呼ぶ 4 関数を期待値で置き換える必要がありました。

### 得られた事実

- `mock_porter` には `potr_service_open_from_config`、`potr_service_get_type`、`potr_service_send`、`potr_err_name` の mock がありません (`test/libsrc/mock_porter/`)。
- `potr_err_name` は `porter-test.c` の `static` 関数で、porter の公開 API ではありません (`prod/src/cmd/porter-test/porter-test.c` の 421 行と 1780 行。WBS 4.2 の作業で判明)。

### 決定

- create-mock スキルで `mock_porter` に porter の公開 API の 3 関数 (`potr_service_open_from_config`、`potr_service_get_type`、`potr_service_send`) の mock を加え、実際の porter に頼る 6 件を期待値で書き換えて `porter-testTest/` へまとめます。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 21:27 | [Q-004](261219-porter-test-layout-discussion.md#q-004-porter-testc-のテストで使う-porter-の関数の置き換え) | A | なし | mock_porter に mock を加える |
| 2026-12-21 06:22 | [Q-011](261219-porter-test-layout-discussion.md#q-011-mock_porter-に加える関数の数の決定の改め) | A | なし (対話での回答) | `potr_err_name` は `porter-test.c` の static 関数で公開 API ではないため、mock は公開 API の 3 関数に改める |

## LADR-004 扱う残課題の範囲

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

261205 の残課題のうち、この案件で扱う範囲を決める必要がありました。

### 得られた事実

- 推進計画 (261211-remaining-backlog-plan) は、BL-001、BL-002、BL-003、BL-005、BL-006 を案件 P07、BL-007 を案件 P06 に割り当てています。
- BL-004 は対策済みです。
- BL-007 の 4 ファイルには、いまも表記の指摘が残っています (2026-12-19 の `text_style_jp.py --mode cpp --dry-run`)。

### 決定

- 261205 の残課題 BL-001、BL-002、BL-003、BL-005、BL-006、BL-007 をこの案件で扱います。
- BL-003、BL-005、BL-006 は、各テストの試験対象を調べたうえで、移し先が規則から一意に決まらない点を確認項目にします。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 21:27 | [Q-005](261219-porter-test-layout-discussion.md#q-005-この案件で扱う残課題の範囲) | C | 自走作業で消化できるようなら、案件の Backlog 全消化を優先したい。 | P07 の全項目と BL-007 |

## LADR-005 規則で決まらないテストの振り分けの原則

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

BL-003 と BL-005 の調査で、複数のソースに固有の行を持つテスト、複数のソースの置き換えに同時に頼るテスト、テストのないソースが見つかりました。振り分けの原則を決める必要がありました。

### 得られた事実

- 調査の結果は `261205-porter-test-diagnostics-backlog.md` の BL-003 と BL-005 の「着手前の調査」にあります。
- 前の案件では、T-05 と T-06 を単純に移して 3 件が SIGSEGV で失敗しました。

### 決定

- テストは主な確認点 (テスト名と確認の内容) のソースのディレクトリへ移します。計測から外れる固有の行は、そのソースのディレクトリに、その行を通す補足のテストを足して補います。既存のテストの確認の内容は変えません。
- 2 本のソースの override や inject に同時に頼るテスト (T-01、T-05 と T-06、T-08) は、ソースごとの確認に分割し、もう一方のソースが作る状態は代替の実装 (fake) で再現します。代替の実装は、実際の OS に疑似の値を渡さない構成にします。実装の段階で成り立たないと分かった項目は、作業を止めて確認します。
- テストのないソースや内部の関数だけのソースには、最小限のテストを足して各ソースのディレクトリを設けます (T-10 の `sampleTraceTest`、T-18 の `validateTest`、T-11 の Key と Arena、T-12 の生成した API)。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 22:22 | [Q-006](261219-porter-test-layout-discussion.md#q-006-複数のソースに固有の行がある場合の振り分け) | A | なし | 主な確認点で移し、外れる行は補足のテストで補う |
| 2026-12-19 22:22 | [Q-007](261219-porter-test-layout-discussion.md#q-007-複数の置き換えや内部の状態が要るテストの扱い) | A | なし | ソースごとに分割し代替の実装で再現する |
| 2026-12-19 22:22 | [Q-008](261219-porter-test-layout-discussion.md#q-008-試験されていないソースのテストの追加) | A | なし | 試験されていないソースにテストを足す |

## LADR-006 補助のソースと生成物の置き場所

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

T-11 と T-12 で、分けた複数のテストが使う補助の C ソースと生成したカタログの置き場所を決める必要がありました。

### 得られた事実

- `hashtable_inject.c`、`filter_test_catalog.c`、`filter_test_context.c` は `*.inject.c` ではない通常の C ソースです (BL-005 の「着手前の調査」)。

### 決定

- 補助の C ソースは親のディレクトリの補助の場所に 1 部を置き、各テストの `ADD_SRCS` から参照します。生成は 1 か所にまとめ、並列の make で競合しない構成にします。共有のヘッダーは親に置き、`INCDIR` で参照します。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 22:22 | [Q-009](261219-porter-test-layout-discussion.md#q-009-複数のテストで使う補助のソースと生成物の置き場所) | A | なし | 親に 1 部を置き、生成は 1 か所 |

## LADR-007 testfw のテスト ディレクトリの例外

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

BL-006 の 4 つのディレクトリを、規則の例外として扱うか移すかを決める必要がありました。

### 得られた事実

- `mockSystemdTest` と `mockInstanceTest` は `how-to-test.md` の例外 (mock の検査、ヘッダーだけの実装) に当てはまります。
- `exportCheckTest` と `testPortTest` は試験している実装があり、例外に当てはまりません (BL-006 の「着手前の調査」)。

### 決定

- `exportCheckTest` と `testPortTest` は `test/src/integration/` へ移し、実際のライブラリに対する検査と独自の main を保ちます。`mockSystemdTest` と `mockInstanceTest` は今の名前のまま、例外の理由を `makepart.mk` に書き、例外の一覧に加えます。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 22:22 | [Q-010](261219-porter-test-layout-discussion.md#q-010-testfw-の黒箱のテストの扱い) | A | なし | 黒箱の 2 つを integration へ移す |
