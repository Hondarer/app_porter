<!--
生成元: agree-before-implement スキル
文書種別: 簡易 ADR (lightadr)
最終更新日時: 2026-12-19 21:27:11 JST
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
| [LADR-003](#ladr-003-porter-test.c-のテストの-mock) | porter-test.c のテストの mock | 2026-12-19 | [Q-004](261219-porter-test-layout-discussion.md#q-004-porter-testc-のテストで使う-porter-の関数の置き換え) |
| [LADR-004](#ladr-004-扱う残課題の範囲) | 扱う残課題の範囲 | 2026-12-19 | [Q-005](261219-porter-test-layout-discussion.md#q-005-この案件で扱う残課題の範囲) |

## LADR-001 実施の時期

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

261205 の残課題 BL-001 と BL-002 の対象のソースと API は、porter サービス再編成 (261219) で大きく変わります。振り分けをいつ行うかを決める必要がありました。

### 得られた事実

- 再編成は `potr_send_thread.c`、`thread_recv_window.c`、`thread_recv_dispatch.c` と、`potr_service_open_from_config`、`potr_service_send` の引数を変えます (`261219-porter-service-reorganization-design.md`)。
- `packetEmissionTest/` の 10 件は、これらのソースの `static` 関数を使います。

### 決定

- 振り分けと `mock_porter` の 4 関数の追加を、porter サービス再編成のフェーズ 1 の前に行います。
- `mock_porter` の 4 関数は現行の引数で作り、再編成のフェーズ 2 で引数を直します。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 21:27 | [Q-001](261219-porter-test-layout-discussion.md#q-001-実施の時期) | A | なし | 再編成のフェーズ 1 の前に行う |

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

`porter-test.c` のテストを `porter-testTest/` にまとめるには、porter の 4 関数を期待値で置き換える必要がありました。

### 得られた事実

- `mock_porter` には `potr_service_open_from_config`、`potr_service_get_type`、`potr_service_send`、`potr_err_name` の mock がありません (`test/libsrc/mock_porter/`)。

### 決定

- create-mock スキルで `mock_porter` に 4 つの関数の mock を加え、実際の porter に頼る 6 件を期待値で書き換えて `porter-testTest/` へまとめます。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 21:27 | [Q-004](261219-porter-test-layout-discussion.md#q-004-porter-testc-のテストで使う-porter-の関数の置き換え) | A | なし | mock_porter に mock を加える |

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
