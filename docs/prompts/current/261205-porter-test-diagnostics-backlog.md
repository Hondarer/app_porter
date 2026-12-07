<!--
生成元: agree-before-implement スキル
文書種別: 残課題一覧 (backlog)
最終更新日時: 2026-12-07 12:07:03 JST
最終更新エージェント: claude code (Opus 5.5) / セッション ID: session_01KJc53QX58Mr98Ysb42caFt
稼働 OS: Linux (WSL)
上流文書: `261205-porter-test-diagnostics-overview.md` (全体管理文書)、`261205-porter-test-diagnostics-design.md` (最終仕様)、`261205-porter-test-diagnostics-discussion.md` (検討用 Markdown)、`261205-porter-test-diagnostics-lightadr.md` (簡易 ADR)。いずれも削除されている場合があります。
下流文書: この残課題一覧を対策する継続作業が開始された場合は、その全体管理文書・検討用 Markdown・最終仕様・残課題一覧のパスを追記します。未作成の場合や、削除されている場合があります。
再開手順: このファイルを開いたエージェントは、作業の前に agree-before-implement スキルを読み込んでください。「整理状態」が「随時追記中」であれば、案件の作業中です。気付いた事項を追記し、第 3 ゲートの前に文書を再構築して整理します。上流文書が存在する場合は、各課題の背景と見送りの判断を上流文書で確認します。存在しない場合は、この文書を単体の残課題一覧として扱います。
-->

# 261205 porter テスト診断 残課題一覧

## 案件の識別

案件名: `261205-porter-test-diagnostics`  
作成日: `2026-12-07`  
整理状態: 随時追記中

この文書は、作業中に判明したものの、今回は対策しない問題点を記録します。第 3 ゲートの前に再構築して整理します。

## 残課題一覧

| 課題 ID | 題名 | 区分 | 優先度 / 影響度 | 状態 |
| --- | --- | --- | --- | --- |
| BL-001 | packetEmissionTest の再構成 (T-15) が振り分けの規則で決まらない | 作業中摘出 | 中 | 未着手 |
| BL-002 | porter-testTest の新設 (T-19) に必要な mock_porter の mock がない | 作業中摘出 | 中 | 未着手 |
| BL-003 | ルートの app の再構成 (T-10、T-16、T-17、T-18) が振り分けの規則で決まらない | 作業中摘出 | 中 | 未着手 |

## BL-001 packetEmissionTest の再構成 (T-15) が振り分けの規則で決まらない

### 概要と問題点

- **現状の事象**: 最終仕様の T-15 は、`app/porter/test/src/libporter/packetEmissionTest/` のテストを、試験対象のソースごとの既存のディレクトリと新設の `potrTcpControlTest/` へ振り分けると定めています。次のテストは、規則で移し先が決まりません。
    - `udp_paths_ping_and_retransmissions_are_sealed_independently` と `selected_data_paths_and_all_control_paths`: `potr_send_thread.c` と `thread_recv_window.c` の `static` 関数を同時に使います。
    - `tcp_locks_cover_sealing_and_writing_on_each_path`: `potr_send_thread.c` の `static` 関数と `potr_tcp_control.c` の関数を一緒に使います。
    - `piggyback_dispatch_accepts_only_adopted_session_data`、`ping_adoption_triggers_initial_flow_control_notification`、`udp_interrupt_ping_wake_targets_both_bidirectional_types`: 主に `ADD_SRCS` で引き込む `thread_recv_dispatch.c` を試験しており、移し先が最終仕様にありません。
- **本来あるべき姿**: 各テストが試験対象のソースのディレクトリにあり、1 本のソースを複数のディレクトリが `TEST_SRCS` に指定しない状態。

### 経緯と見送り理由

- **摘出契機**: 2026-12-07 の作業 4.5 の着手時に、委譲先 (kiro-cli の claude-opus-5.5) が最終仕様の停止条件 (複数のソースの `static` 関数を同時に使うなど、振り分けられないテストがある場合) に当たると報告しました。
- **今回の見送り理由**: 最終仕様は、この場合に作業を止めて確認項目を追加すると定めています。ユーザーの自走の指示のもとでは問い合わせずに残課題とし、先へ進みました。`packetEmissionTest/` は元の構成のまま残しています。

### 影響範囲とリスク

- **影響対象**: `app/porter/test/src/libporter/packetEmissionTest/` と、`potr_send_thread.c`、`potr_health_thread.c`、`potr_recv_thread.c`、`thread_recv_window.c` を `TEST_SRCS` に指定する複数のディレクトリ。
- **放置した場合のリスク**: 同じソースのカバレッジが複数のディレクトリに分かれたままになり、命名の規則 (試験対象のソースのディレクトリ) から外れたディレクトリが残ります。

### 推奨される対応策

- **恒久対応案**: 複数のソースにまたがるテストの置き場所 (結合寄りのディレクトリを設けるか、主な対象のソースへ寄せるか) と、`thread_recv_dispatch.c` のテスト ディレクトリの新設の要否を確認項目にして合意し、振り分けます。

## BL-002 porter-testTest の新設 (T-19) に必要な mock_porter の mock がない

### 概要と問題点

- **現状の事象**: 最終仕様の T-19 は、`cmd/porterTestOutputTest/` と `cmd/porterTestOutputTracerTest/` を `cmd/porter-testTest/` にまとめ、`mock_porter` の期待値へ書き換えると定めています。`porter-test.c` が呼ぶ `potr_service_open_from_config`、`potr_service_get_type`、`potr_service_send`、`potr_err_name` の mock が `mock_porter` にないため、実際の porter に頼る 6 件 (`do_open` 系 4 件、`do_close_reports_close_failure`、`main_reports_close_failure_at_exit`) を書き換えられません。
- **本来あるべき姿**: `porter-test.c` のテストが 1 つのディレクトリにあり、porter の関数を mock の期待値で試験している状態。

### 経緯と見送り理由

- **摘出契機**: 2026-12-07 の作業 4.5 の着手時に、委譲先が報告しました。
- **今回の見送り理由**: `mock_porter` を拡張するか、`.inject.c` でスタブにするかは最終仕様から決まらず、自走の指示のもとでは問い合わせずに残課題としました。2 つのディレクトリは元の構成のまま残しています。

### 影響範囲とリスク

- **影響対象**: `app/porter/test/src/cmd/porterTestOutputTest/`、`porterTestOutputTracerTest/`、`mock_porter`。
- **放置した場合のリスク**: `porter-test.c` のテストが 2 つのディレクトリに分かれ、命名の規則から外れたままになります。

### 推奨される対応策

- **恒久対応案**: create-mock スキルで `mock_porter` に 4 つの関数の mock を加え、6 件を期待値で書き換えて `porter-testTest/` へまとめます。

## BL-003 ルートの app の再構成 (T-10、T-16、T-17、T-18) が振り分けの規則で決まらない

### 概要と問題点

- **現状の事象**: 最終仕様の再構成のうち、次の 4 つは、最終仕様の停止条件に当たり実施していません。
    - T-10 (string-catalog-sample の `cmd/sampleMessagesTest/`): 新設の `cmd/sampleTraceTest/` (`gen/sample_trace.c`) へ移すテストが見つかりません。
    - T-16 (string-catalog-sample の `cmd/sampleFilterTest/`): `sampleFilterShareTest` の 16 件を、`share.c` と `share_region.c` のどちらのディレクトリへ移すかが一意に決まりません。
    - T-17 (`cmd/sampleFilterShareClockTest/`): T-16 の移し先に依存します。
    - T-18: `rejects_duplicate_descriptor_attributes` が、`access.c` と `path.c` のどちらも試験していません。
- **本来あるべき姿**: 各テストが試験対象のソースのディレクトリにあり、1 本のソースを複数のディレクトリが `TEST_SRCS` に指定しない状態。

### 経緯と見送り理由

- **摘出契機**: 2026-12-07 の作業 4.11 で、委譲先 (kiro-cli の claude-opus-5.5) が報告しました。T-09 と T-20 は実施済みです。
- **今回の見送り理由**: 最終仕様は、振り分けられないテストや移すテストが見つからない場合に作業を止めて確認項目を追加すると定めています。ユーザーの自走の指示のもとでは問い合わせずに残課題とし、元の構成のまま残しました。

### 影響範囲とリスク

- **影響対象**: `app/string-catalog-sample/test/src/cmd/` の該当ディレクトリと、T-18 の対象のテスト ディレクトリ。
- **放置した場合のリスク**: 命名の規則から外れたディレクトリと、複数のディレクトリに分かれたカバレッジが残ります。

### 推奨される対応策

- **恒久対応案**: 各テストの試験対象を読み直し、移し先 (新設の要否、どのソースのディレクトリへ寄せるか、試験対象のないテストの扱い) を確認項目にして合意したうえで再構成します。
