<!--
生成元: agree-before-implement スキル
文書種別: 残課題一覧 (backlog)
最終更新日時: 2026-12-21 03:26:00 JST
最終更新エージェント: claude code (Opus 5.5、セッション c-mod-main-wsl)
稼働 OS: Linux (WSL)
上流文書: `261205-porter-test-diagnostics-overview.md` (全体管理文書)、`261205-porter-test-diagnostics-design.md` (最終仕様)、`261205-porter-test-diagnostics-discussion.md` (検討用 Markdown)、`261205-porter-test-diagnostics-lightadr.md` (簡易 ADR)。いずれも削除されている場合があります。
下流文書: BL-001、BL-002、BL-003、BL-005、BL-006、BL-007 の継続作業: `261219-porter-test-layout-overview.md` (全体管理文書)、`261219-porter-test-layout-design.md` (最終仕様)、`261219-porter-test-layout-discussion.md` (検討用 Markdown)、`261219-porter-test-layout-lightadr.md` (簡易 ADR)、`261219-porter-test-layout-backlog.md` (残課題一覧)。 この残課題一覧を対策する継続作業が開始された場合は、その全体管理文書・検討用 Markdown・最終仕様・残課題一覧のパスを追記します。未作成の場合や、削除されている場合があります。 BL-004 の継続作業: `261209-porter-bidir-connect-race-overview.md` (全体管理文書)、`261209-porter-bidir-connect-race-discussion.md` (検討用 Markdown)、`261209-porter-bidir-connect-race-design.md` (最終仕様)。 推進計画 (261211-remaining-backlog-plan): `../../../../general/docs/prompts/current/261211-remaining-backlog-plan-overview.md` (全体管理文書)、`../../../../general/docs/prompts/current/261211-remaining-backlog-plan-design.md` (最終仕様)。
再開手順: このファイルを開いたエージェントは、作業の前に agree-before-implement スキルを読み込んでください。「整理状態」が「随時追記中」であれば、案件の作業中です。気付いた事項を追記し、第 3 ゲートの前に文書を再構築して整理します。上流文書が存在する場合は、各課題の背景と見送りの判断を上流文書で確認します。存在しない場合は、この文書を単体の残課題一覧として扱います。
-->

# 261205 porter テスト診断 残課題一覧

## 案件の識別

案件名: `261205-porter-test-diagnostics`  
作成日: `2026-12-07`  
整理状態: 整理済み (2026-12-07)

この文書は、作業中に判明したものの、今回は対策しない問題点を記録します。第 3 ゲートの前に再構築して整理します。

## 残課題一覧

| 課題 ID | 題名 | 区分 | 優先度 / 影響度 | 状態 |
| --- | --- | --- | --- | --- |
| BL-001 | packetEmissionTest の再構成 (T-15) が振り分けの規則で決まらない | 作業中摘出 | 中 | 対応済み (継続案件 261219-porter-test-layout。第 3 ゲート待ち) |
| BL-002 | porter-testTest の新設 (T-19) に必要な mock_porter の mock がない | 作業中摘出 | 中 | 対応済み (継続案件 261219-porter-test-layout。第 3 ゲート待ち) |
| BL-003 | ルートの app の再構成 (T-10、T-16、T-17、T-18) が振り分けの規則で決まらない | 作業中摘出 | 中 | 対応済み (継続案件 261219-porter-test-layout。第 3 ゲート待ち) |
| BL-005 | cplat の再構成 (T-01、T-02、T-05、T-06、T-08、T-11、T-12) が振り分けの規則で決まらない | 作業中摘出 | 中 | 対応済み (継続案件 261219-porter-test-layout。第 3 ゲート待ち) |
| BL-004 | 双方向の通信種別で、自端が CONNECTED になっても相手側が DATA を受け付けず、最初の送信が破棄される (porter-bench の p7 の失敗) | 作業中摘出 | 高 | 対策済み (継続案件 `261209-porter-bidir-connect-race`) |
| BL-006 | testfw の 4 つのテスト ディレクトリが AC-02 の規則の例外に列挙されていない | 作業中摘出 | 低 | 対応済み (継続案件 261219-porter-test-layout。第 3 ゲート待ち) |
| BL-007 | 改名したテストのファイルに、改名の前からある表記の指摘が残る | 作業中摘出 | 低 | 対応済み (継続案件 261219-porter-test-layout。第 3 ゲート待ち) |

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
- **継続作業での経緯と対処**: 2026-12-11: 推進計画 (261211-remaining-backlog-plan) の案件 P07 に割り当てました (状態: 未着手)。 2026-12-11: 推進計画 (261211-remaining-backlog-plan) で、恒久対応案の行が porter `87499af` (Q-041 の回答と p7 の残課題の記録) で BL-004 向けの文に誤って置き換えられていたことを確認しました。テスト構成の規則 (試験対象のソース 1 本にテスト ディレクトリ 1 つ) に基づく移し先の案へ訂正しました。分割の可否、ソースをまたぐ確認の残し方、ディレクトリの新設は、推進計画の案件 P07 で改めて確認項目にします。

### 影響範囲とリスク

- **影響対象**: `app/porter/test/src/libporter/packetEmissionTest/` と、`potr_send_thread.c`、`potr_health_thread.c`、`potr_recv_thread.c`、`thread_recv_window.c` を `TEST_SRCS` に指定する複数のディレクトリ。
- **放置した場合のリスク**: 同じソースのカバレッジが複数のディレクトリに分かれたままになり、命名の規則 (試験対象のソースのディレクトリ) から外れたディレクトリが残ります。

### 推奨される対応策

- **恒久対応案**: `packetEmissionTest/` を廃止し、各テストを試験対象のソースのディレクトリへ移します。1 本のソースだけを試験する 4 件は、`potrRecvThreadTest/` (2 件)、`potrHealthThreadTest/` (1 件)、`potrSendThreadTest/` (1 件) へ移します。2 本のソースの関数を同時に使う 3 件は、ソースごとのテストに分割し、`potr_send_thread.c` の分を `potrSendThreadTest/` へ、`thread_recv_window.c` の分を `threadRecvWindowTest/` へ、`potr_tcp_control.c` の分を新設の `potrTcpControlTest/` へ置きます。`thread_recv_dispatch.c` を試験する 3 件は、同ソースを `TEST_SRCS` に指定する `threadRecvDispatchTest/` を新設して移します。各 `.inject.c` と `.inject.h` は移し先の 1 組へまとめます。分割で失われる、2 本のソースをまたぐ送出通番の連続の確認は、各ソースのテストで「共有の送信セッションの続きから採番すること」を確かめる形に置き換えます。

### 継続作業での経緯と対処

- 2026-12-21 (継続案件 261219-porter-test-layout): 2026-12-19 に着手しました (Q-001 から Q-003 で A を選択)。`packetEmissionTest/` を廃止し、potrRecvThreadTest、potrHealthThreadTest、potrSendThreadTest、threadRecvWindowTest と、新設の potrTcpControlTest、threadRecvDispatchTest の 6 ディレクトリへ振り分けました。Linux で 124 件が成功し、分割していない 115 件の結果が一致し、実行の欠落はありません。Windows とルート 1cc689fb の CI (実行 50630940194) でも成功しました。

## BL-002 porter-testTest の新設 (T-19) に必要な mock_porter の mock がない

### 概要と問題点

- **現状の事象**: 最終仕様の T-19 は、`cmd/porterTestOutputTest/` と `cmd/porterTestOutputTracerTest/` を `cmd/porter-testTest/` にまとめ、`mock_porter` の期待値へ書き換えると定めています。`porter-test.c` が呼ぶ `potr_service_open_from_config`、`potr_service_get_type`、`potr_service_send`、`potr_err_name` の mock が `mock_porter` にないため、実際の porter に頼る 6 件 (`do_open` 系 4 件、`do_close_reports_close_failure`、`main_reports_close_failure_at_exit`) を書き換えられません。
- **本来あるべき姿**: `porter-test.c` のテストが 1 つのディレクトリにあり、porter の関数を mock の期待値で試験している状態。

### 経緯と見送り理由

- **摘出契機**: 2026-12-07 の作業 4.5 の着手時に、委譲先が報告しました。
- **今回の見送り理由**: `mock_porter` を拡張するか、`.inject.c` でスタブにするかは最終仕様から決まらず、自走の指示のもとでは問い合わせずに残課題としました。2 つのディレクトリは元の構成のまま残しています。
- **継続作業での経緯と対処**: 2026-12-11: 推進計画 (261211-remaining-backlog-plan) の案件 P07 に割り当てました (状態: 未着手)。

### 影響範囲とリスク

- **影響対象**: `app/porter/test/src/cmd/porterTestOutputTest/`、`porterTestOutputTracerTest/`、`mock_porter`。
- **放置した場合のリスク**: `porter-test.c` のテストが 2 つのディレクトリに分かれ、命名の規則から外れたままになります。

### 推奨される対応策

- **恒久対応案**: create-mock スキルで `mock_porter` に 4 つの関数の mock を加え、6 件を期待値で書き換えて `porter-testTest/` へまとめます。

### 継続作業での経緯と対処

- 2026-12-21 (継続案件 261219-porter-test-layout): `mock_porter` に `potr_service_open_from_config`、`potr_service_get_type`、`potr_service_send` の 3 関数の mock を加えました。`potr_err_name` は `porter-test.c` の `static` 関数のため、mock は不要でした。`porter-testTest/` を新設し、旧 2 ディレクトリを削除して、6 件を mock の期待値で書き換えました。Linux で 29 件、Windows、CI で成功しました。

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
- **継続作業での経緯と対処**: 2026-12-11: 推進計画 (261211-remaining-backlog-plan) の案件 P07 に割り当てました (状態: 未着手)。

### 影響範囲とリスク

- **影響対象**: `app/string-catalog-sample/test/src/cmd/` の該当ディレクトリと、T-18 の対象のテスト ディレクトリ。
- **放置した場合のリスク**: 命名の規則から外れたディレクトリと、複数のディレクトリに分かれたカバレッジが残ります。

### 推奨される対応策

- **恒久対応案**: 各テストの試験対象を読み直し、移し先 (新設の要否、どのソースのディレクトリへ寄せるか、試験対象のないテストの扱い) を確認項目にして合意したうえで再構成します。

### 着手前の調査

2026-12-19 21:36 に、継続案件 261219-porter-test-layout で GPT-6.3-Astra が読み取りだけで調べた結果です (まとめ役が要約せずに転記)。行番号は調査の時点のものです。件数と「固有」の行数は、既存の Linux の results の `*.c.gcov.md` から数えた試算で、移動後の実測ではありません。

#### 判定の根拠

- `framework/testfw/docs/how-to-test.md:5–15,75–85,101,178–199` では、計測と override の対象を `TEST_SRCS` 1 本に限定し、同じ語幹の OS 別実装と共通実装をまとめます。外部の依存実装は `ADD_SRCS`、直下の補助実装は自動収集です。どちらも対象の計測を補えません。
- `app/porter/docs/prompts/current/261205-porter-test-diagnostics-design.md:325–333,338–370,402,728–731` では、主に分岐を試すソースへ移し、override や inject が必要ならその提供元へ移します。振り分け不能または新設先が空なら停止します。共有ヘッダーは親に置き、`INCDIR` で参照します。inject の組は対象側に集約します。ケースの追加・分割や確認内容の変更には AC-03～05 の比較方法の合意が要ります。
- 同名の `-backlog.md:85–89,145–151,178–181` と現行ソースを照合しました。件数は OS 条件を含むテスト定義数です。以下の「固有」は元のディレクトリの既存 Linux `results/<suite.test>/*.c.gcov.md` で、そのケースだけが実行した行です。減少数は各移し先に残るケースの実行行の和集合と元の差です。分岐数や移動後の実測値ではありません。

#### 各テストの調査

##### T-10 は 7 件と 1 件に分かれ、Trace は 0 件

`app/string-catalog-sample/test/src/cmd/` を基準にします。製品は同 app の `prod/src/cmd/string-catalog-command-sample/gen/` です。

- `sampleMessagesTest/sampleMessagesTest.cc:65` の `second_catalog_is_consistent` は 76 行で `sample_metrics_catalog` (sample_metrics.c:142) を `cplat_string_catalog_verify` (cplat の string_catalog/string_catalog_format.c:132) に渡します。新設の `sampleMetricsTest` へ移します。
- 24,45,85,129,187,206,248 行は `sampleMessagesTest` に残します。`sample_messages_entries/entry_count/catalog/entry` (sample_messages.c:209,216,246,253) と型付きラッパー (sample_messages.h:285,313,402) が対象です。
- `sample_trace_catalog/verify` (sample_trace.c:243,278) の呼び出しも実行行もありません。案 A は `sampleTraceTest` を新設し、整合性検査を 1 件追加して計測を始めます。案 B は新設を保留し、不要なリンクを外します。件数は維持できますが Trace は未計測で、T-10 の変更が必要です。Metrics の改名だけで Trace に充当する根拠はありません。

##### T-16 と T-17 は解錠失敗の扱いが分かれ目

現行の `sampleFilterTest/` は 29 件で、うち `sampleFilterShareTest.cc` は記録の 16 件に対し 14 件です。製品は `prod/src/cmd/string-catalog-filter-sample/` です。

- `sampleFilterFileTest.cc:75–226` の 6 件は `sample_filter_file_load/save` (sample_filter_file.c:40,152) から `sampleFilterFileTest` へ、`sampleFilterWarningTest.cc:34–116` の 4 件は `sample_filter_warning_format` (sample_filter_warning.c:40) から `sampleFilterWarningTest` へ移します。
- `sampleFilterSequenceNumberTest.cc:10` は `sample_worker_next_sequence_number` (sample_worker_context.c:30) なので `sampleWorkerContextTest`、`sampleFilterOutputTest.cc:88–169` の 4 件は生成ヘッダーの出力関数 (gen/sample_worker_trace.h:727,921) と `sample_worker_trace_set_tracer/create_filter/set_filter/write` (gen/sample_worker_trace.c:466,494,504,524) なので `sampleWorkerTraceTest` です。`sampleFilterTestSupport.h` は親の `cmd/` へ移します。
- Share の 171,195,230,270,296,324,399,587,660,730 行は配布、受信、破損後の復旧を確認します。`sample_filter_share_open/close/publish/get_source/get_source_lock` (sample_filter_share.c:69,132,148,178,192) を経由し、受信は cplat の `filter_slot.c:693,774,914,2488` で状態取得、判定、書式化、再読込を行います。`sampleFilterShareTest` を推します。324 行は出力、587 行はロックも使いますが、確認点は配布内容の反映です。
- 471,492 行は open 経由で `sample_filter_share_region_open` (sample_filter_share_region.c:56,84) のサイズ条件を試します。520 行は同ファイルの `sample_filter_share_lock_acquire/release` (202,296) を直接試すため `sampleFilterShareRegionTest` です。558 行は open の解錠エラー処理 (sample_filter_share.c:109–112) と region 側の unlock (305–306) に依存します。471 行の固有行は Share 2、Region 3、558 行は 3、1 です。
- 案 A は 471,520,558 行を Region、残り 11 件を Share に置き、相手を `ADD_SRCS` にします。558 行の mock を維持できる構成で、既存行は Region 84/84、Share 60/67 が残る試算です。案 B は 471,492,520,558 行を Region に置き、Share 側にもサイズ不足と解錠失敗を模擬する独立ケースを設けます。境界の mock と件数追加が必要ですが、両側の分岐を計測できます。
- T-17 の `sampleFilterShareClockTest/sampleFilterShareClockTest.cc:13,66` は時計失敗時の acquire を試すため、指定どおり `sampleFilterShareRegionTest/sampleFilterShareRegionClockTest.cc` に統合します。T-16 の判断を待つのは共通のビルド設定です。

##### T-18 は validate.c に独立した対象がある

`app/struct-meta/test/src/structMetaAccessTest/structMetaAccessTest.cc` が対象です。定義は同 app の `prod/libsrc/struct_meta/` にあります。

- 32–152 行の 6 件は `struct_meta_descriptor_find_field/find_attribute` (access/access.c:49,93) なので `accessTest`、198 行は `struct_meta_path_resolve_const/resolve` (access/path.c:29,65) なので `pathTest` です。
- 180 行の `rejects_duplicate_descriptor_attributes` は 189 行で `struct_meta_descriptor_validate` (meta/validate.c:42) だけを呼びます。現状は `ADD_SRCS` で、専用ディレクトリがありません。221,280 行も検証とパス解決を両方確認します。
- 案 A は T-18 の 2 先に `validateTest` を追加し、180 行だけを移します。幅の 2 件はアドレスや解決結果を確認する `pathTest` に残し、validate.c を依存にします。案 B は幅の 2 件も検証と解決に分割し、共通データを親ヘッダーへ移します。両側を計測できますが件数が増えます。

### 継続作業での経緯と対処

- 2026-12-21 (継続案件 261219-porter-test-layout): string-catalog-sample の T-10、T-16、T-17 を 9 ディレクトリへ振り分け、42 件が成功しました。struct-meta の T-18 を accessTest、pathTest、新設の validateTest へ振り分け、12 件が成功しました。どちらも Windows と CI で成功しました。

## BL-004 双方向の通信種別で、自端が CONNECTED になっても相手側が DATA を受け付けず、最初の送信が破棄される (porter-bench の p7 の失敗)

### 概要と問題点

- **現状の事象**: Windows の 250 回の反復で、p7 の起動の 15% から 20% が `[P7] stage=register_incomplete` で失敗しました。登録を終えなかったクライアントは、すべて `connected=1 registered=0` です。
- **原因 (コードの読解と、Linux での一時的な診断のビルドによる確認)**:
    - p7 は `POTR_TYPE_UNICAST_BIDIR_N1` のサーバーと `POTR_TYPE_UNICAST_BIDIR` のクライアントを使います。接続の確立では、クライアントが先に CONNECTED になり、サーバー側のピアは、クライアントの 2 通目の PING が届いてから CONNECTED になります。
    - `potr_service_send` は自端の `health_alive` だけを見て `POTR_OK` を返します。サーバーは、未接続のピアからの DATA を受信ウィンドウから取り出して破棄します (`thread/thread_recv_slot.c`。公開ヘッダー `porter_type.h` の仕様どおり)。通番は進むため、再送されません。
    - p7 は、サーバー側の接続済みピア数を待たずに、登録を 1 回だけ送ります (`porter-bench.cc` の `run_p7`)。同じ通信種別の p2 は、送信の前にサーバー側の接続済みピア数を待っています。
    - 診断の `server_peer_connected` は、`registered=0` のとき必ず 0 になる表示で、サーバーの接続の状態を示していません。
- **本来あるべき姿**: 自端が CONNECTED になった時点で、相手側も DATA を受け付けること。自端が CONNECTED になる条件に、相手側の接続の確立が含まれていないことが、この事象の本質です。ライブラリでこれが満たされれば、p7 を含むすべての利用者で、最初の送信が破棄されなくなります。

### 経緯と見送り理由

- **摘出契機**: 2026-12-07 の作業 4.17 (p7 の反復) と、その結果を受けた読み取りだけの原因の調査 (Fable)。
- **今回の扱い**: 最終仕様に従い、修正の範囲を確認項目 (検討用 Markdown の Q-041) で確かめました。回答は「ライブラリを直す (別の案件として起こし、この案件では残課題に記録する)」で、優先度を高とし、次の案件で最優先に検討します。この案件では、ライブラリも p7 も変更していません。
- **継続作業での経緯と対処**: 2026-12-11: 推進計画 (261211-remaining-backlog-plan) で、恒久対応案が実際の対策 (porter `71db979`) と逆の古い案 (p7 で待つ) のままだったため、実際の対策に合わせて訂正しました。誤りの発生元は porter `87499af` で、BL-004 に反映するはずの文が BL-001 の行に書き込まれていました。

### 影響範囲とリスク

- **影響対象**: `prod/src/cmd/porter-bench/porter-bench.cc` の p7。ライブラリの仕様として、`unicast_bidir` と `unicast_bidir_n1` で CONNECTED の直後に送る利用者すべて。
- **放置した場合のリスク**: p7 の失敗が CI と手動の計測で断続的に起き、ほかの不具合の兆候と区別しにくくなります。

### 推奨される対応策

- **確認済みの事項**: 2026-12-07 に、一時的な診断のビルドで、失敗した起動ではサーバーの接続済みピア数が 4 であり、ライブラリの `drop DATA elem while health_alive=0` のトレースが出ていることを確かめました。Linux でも p7 の起動の 18% が同じ表示で失敗します (Windows は 15% から 20%)。
- **恒久対応案**: ライブラリの受信側で、相手の PING を受信している経路に届いた有効な DATA を往復の疎通の証拠として扱い、接続を確立して CONNECTED を通知してから配送します。電文の形式は変えません。p7 には登録の前の待機を加えず、失敗時の診断の表示を直します (porter `71db979` で対策済み)。

### 継続作業での経緯と対処

- 2026-12-09 06:33: 継続案件 `261209-porter-bidir-connect-race` (`261209-porter-bidir-connect-race-overview.md`) で検討を開始しました。状態を「検討中」にしました。
- 2026-12-09 06:43: 対策の方針が決まりました (受信側で、相手の PING を受信している経路に届いた有効な DATA を往復の疎通の証拠として扱い、CONNECTED を通知してから配送する。電文の形式は変えない。p7 には待機を加えず、診断の表示を直す。受入は p7 の 250 回の反復を両 OS で)。最終仕様は `261209-porter-bidir-connect-race-design.md` です。
- 2026-12-09 18:20: 対策が完了しました。受信側で、相手の PING を受信している経路に届いた有効な DATA で接続を確立してから配送するよう、ライブラリを直しました (porter `71db979`)。p7 の失敗時の表示から `server_peer_connected` を外し、サーバーの接続済みピア数を全体の値で表示します。p7 の起動 350 回 (5 つの並び × 50 回) の反復で、Linux と Windows ともに失敗は 0 件でした (対策の前は Windows で 15% から 20%)。CI 48181427285 も成功しました。状態を「対策済み」にしました。

## BL-005 cplat の再構成 (T-01、T-02、T-05、T-06、T-08、T-11、T-12) が振り分けの規則で決まらない

### 概要と問題点

- **現状の事象**: 最終仕様の cplat の再構成 13 項目のうち、T-03、T-04、T-07、T-13、T-14、T-22 は実施しました。次の 7 項目は、最終仕様の停止条件に当たり、元の構成のまま残しています。
    - T-05、T-06 (sym_loader): 移した 3 件が SIGSEGV で失敗しました。ハンドルの解放が `sym_loader_internal.h` のインライン関数を経由して `init.c` または `resolve.c` と `dispose.c` の両方から呼ばれ、3 件は両方の override に頼るため、どちらのディレクトリにも振り分けられません。`makepart.mk` は元に戻し、変更前と一致することを確かめました。
    - T-01 (net): `socketWatchTest` にも `socketTest` のフィクスチャとサブ手順が必要で、親の `net/` に置く共有のヘッダーが要ります。
    - T-02 (clock): 20 件はすべて `local_time.c` の公開 API を通して試験しており、テスト名から見た対象と、テストごとに固有のカバレッジ行から見た対象が多くの件で食い違います。
    - T-08 (service): `serviceLinuxTest` の 3 つのフィクスチャ (67 件すべて) が `service_linux_events.c` の inject のアクセサーを使っており、inject を移すと `service_linux.c` のテストが振り分けられなくなります。
    - T-11 (hashtable): `hashtable_arena.c` と `hashtable_key.c` に公開 API がなく、主な試験対象を決められません。補助ソース `hashtable_inject.c` を複数のディレクトリで共有する方法も最終仕様にありません。
    - T-12 (string_catalog filter): 11 ファイルすべてが補助ソースと生成したカタログを使い、3 つのディレクトリでの共有の仕方が最終仕様から決まりません。
- **本来あるべき姿**: 各テストが試験対象のソースのディレクトリにあり、1 本のソースを複数のディレクトリが `TEST_SRCS` に指定しない状態。

### 経緯と見送り理由

- **摘出契機**: 2026-12-07 の作業 4.8 で、委譲先 (kiro-cli の claude-opus-5.5) が報告しました。
- **今回の見送り理由**: 最終仕様の停止条件に当たり、自走の指示のもとで問い合わせずに残課題としました。
- **継続作業での経緯と対処**: 2026-12-11: 推進計画 (261211-remaining-backlog-plan) の案件 P07 に割り当てました (状態: 未着手)。

### 確認が必要な委譲先の判断

- T-13 で、`decompile_then_recompile_matches_original_bytes` は、名前ではデコンパイルの試験ですが、固有のカバレッジ行は `compile.c` が 57、`image.c` が 46 です。委譲先は、元のファイル (Decompile) の主題に合わせて `filterImageTest` へ置きました。
- T-13 で同じフィクスチャを 2 本のファイルに複製したため、`check_c_blank_lines` の既存と同じ種類の指摘が 3 件増えました。

### 影響範囲とリスク

- **影響対象**: `app/cplat/test/src/libcplatTest/` の net、clock、sym_loader、service、hashtable、string_catalog の該当ディレクトリ。
- **放置した場合のリスク**: 命名の規則から外れたディレクトリと、複数のディレクトリに分かれたカバレッジが残ります。

### 推奨される対応策

- **恒久対応案**: 補助ソースと共有のヘッダーの置き場所の規則、複数のソースの override に頼るテストの置き場所、主な試験対象の決め方 (テスト名か固有のカバレッジ行か) を確認項目にして合意し、再構成します。

### 着手前の調査

2026-12-19 21:36 に、継続案件 261219-porter-test-layout で GPT-6.3-Astra が読み取りだけで調べた結果です (まとめ役が要約せずに転記)。行番号は調査の時点のものです。件数と「固有」の行数は、既存の Linux の results の `*.c.gcov.md` から数えた試算で、移動後の実測ではありません。

#### 判定の根拠

- `framework/testfw/docs/how-to-test.md:5–15,75–85,101,178–199` では、計測と override の対象を `TEST_SRCS` 1 本に限定し、同じ語幹の OS 別実装と共通実装をまとめます。外部の依存実装は `ADD_SRCS`、直下の補助実装は自動収集です。どちらも対象の計測を補えません。
- `app/porter/docs/prompts/current/261205-porter-test-diagnostics-design.md:325–333,338–370,402,728–731` では、主に分岐を試すソースへ移し、override や inject が必要ならその提供元へ移します。振り分け不能または新設先が空なら停止します。共有ヘッダーは親に置き、`INCDIR` で参照します。inject の組は対象側に集約します。ケースの追加・分割や確認内容の変更には AC-03～05 の比較方法の合意が要ります。
- 同名の `-backlog.md:85–89,145–151,178–181` と現行ソースを照合しました。件数は OS 条件を含むテスト定義数です。以下の「固有」は元のディレクトリの既存 Linux `results/<suite.test>/*.c.gcov.md` で、そのケースだけが実行した行です。減少数は各移し先に残るケースの実行行の和集合と元の差です。分岐数や移動後の実測値ではありません。

#### 各テストの調査

現配置は `app/cplat/test/src/libcplatTest/`、製品は `app/cplat/prod/libsrc/cplat/` の同名モジュールを基準にします。

##### T-01 は watch の 32 件に加えて wait_cancel が 1 件

`net/socketTest/socketTest.cc` は 90 件です。`watch_*` 32 件と 395 行の `wait_cancel_create_propagates_startup_result` は `net/socketWatchTest` 候補です。`cplat_socket_wait_cancel_create` と `cplat_socket_watch_attach/wait_readable_multi/sendto_multi/send_all/recv_all/connect` は socket_watch_linux.c:124,233,296,469,557,574,591、socket_watch_windows.c:277,384,519,627,696,713,730 にあります。5003 行は監視中でも `cplat_socket_accept` (socket_linux.c:260、socket_windows.c:235) の結果が主で、残り 57 件側です。Linux の既存 71 件ではこの区分で両ソースの実行行を維持できます。

`socketTest.cc:85,132,160–241` の共通処理とサブ手順は `net/socketTestSupport.h` に置けます。相対 include またはエビデンス入力指定が必要です (test-subprocedures.md:33)。Windows の後処理は `socket_windows.inject.c:13` のリセットを使い、395,422 行は `socket_windows.c:99` の startup 内の WSAStartup 失敗を要求します (socket_watch_windows.c:290,404)。

案 A は 2 件を socketTest に残し、Watch 側はリセット不要のフィクスチャに分けます。監視側の初期化失敗分岐が計測から外れます。案 B は 33 件を移し、Watch 側で startup の戻り値を制御する代替実装を用意します。実際の WSAStartup 呼び出し確認は socketTest に分けます。既存の確認手順が変わります。

##### T-02 は時刻変換とタイム ゾーン規則を区別する

`clock/localTimeTest/localTimeTest.cc` は 26 件です。48 行は型の ABI (prod/include/cplat/clock/local_time.h:71) のみで、236 行以降の Linux 限定部分が 20 件です。

- 91–204 行とキャッシュ・書式・引数の検査は `localTimeTest` が自然です。`cplat_local_time_from_civil/get_nanosecond/get_utc/get_civil/complete/set_ambiguous/add_timespan/add_days/add_months/add_years/format_rfc3339` は local_time.c:78,283,297,326,364,418,455,471,479,487,624 です。
- 312,359,383,422,444,467,513 行は重複時刻、欠落時刻、地域データ、将来規則などを公開 API 経由で試します。local_time.c:812 から `cplat_internal_clock_local_resolve` (clock_local_rules_linux.c:131、clock_local_rules_windows.c:73) へ進みます。383 行は Linux 規則に固有 124 行、288 行の書式拒否は規則 11 行と local_time 1 行、663 行のゼロ加算は local_time 14 行と timespan 4 行 (timespan.c:48,55)、831 行は calendar 2 行、規則 3 行、local_time 1 行です。
- 案 A は上記 7 件を新設の `clockLocalRulesTest`、残り 19 件を `localTimeTest` に置きます。依存を相互に `ADD_SRCS` とし、規則 56/474 行、local_time 3/278 行が計測から外れる試算です。案 B は全件を残し、規則を直接試すケースを新設先に追加します。公開 API の計測を維持できます。両案とも calendar、utc_time、timespan は既存の専用先で不足を確認します。Linux 限定の 7 件だけでは Windows の規則を試せません。

##### T-05/T-06 は失敗後の再解放まで同じ mock が必要

`runtime/symLoaderInitTest/symLoaderInitTest.cc:210` の設定置換失敗は `cplat_sym_loader_init` (sym_loader_init.c:186,290)、`runtime/symLoaderResolveTest/symLoaderResolveTest.cc:712,751` の確保失敗とシンボル不在は `cplat_sym_loader_count` (sym_loader_resolve.c:203,688,517) が入口です。3 件とも `cplat_sym_loader_dispose` (sym_loader_dispose.c:27,64) で再試行します。各翻訳単位の `cplat_sym_loader_close_usable` (sym_loader_internal.h:78,100,102) が同じ疑似ハンドルを扱います。片方を通常コンパイルすると実 OS に渡り得ます。SIGSEGV は残課題の記録です。

- 案 A は初回失敗と保持を Init/Resolve に残し、保持状態を再現した再解放を既存の `symLoaderDisposeTest` に分けます。後処理でも疑似ハンドルを実 OS に渡さない設計が必要です。各側を計測できますが、一連の再試行の確認が分断されます。
- 案 B は 3 件を専用の統合テストに分け、両方の override を有効にします。連続性は保てますが、製品ソースの重複計測を避ける別設定と例外の合意が必要です。通常の `ADD_SRCS` だけでは成立しません。他のケースは元の Init/Resolve に残し、dispose は依存にするのが仕様です。

##### T-08 は準備と検査本体で inject の用途が違う

`service/serviceLinuxTest/` の 67 件は Linux 限定です。

- `serviceLinuxTest.cc:190–930` の 15 件は `service.c:88,95,124` の公開 API から `cplat_internal_service_os_prepare_run/install/uninstall` (service_linux.c:227,389,647) を試します。1062 行は notify 系 (257,291,305,337) が主です。171–183 行の初期化・終了処理は events の inject に依存します。
- `serviceLinuxSessionTest.cc:283–745` の 14 件は `record_existing_sessions/on_session_new/on_session_removed/on_properties_changed` (service_linux_events.c:813,911,930,1047) です。`serviceLinuxRunTest.cc:1117–1938` の 13 件は抑止ロックの取得・返信・解放 (同:524,569,608,660)、本体 1024 行は events_start/stop (278,375) なので `serviceLinuxEventsTest` です。
- 本体 1000 行と Run 358–1087 行の 22 件は起動失敗、通知、再読込、監視タイマーなどです。`cplat_service_run` (service.c:147) から os_run (service_linux.c:358) とイベント処理 (service_linux_events.c:278,666,1129) にまたがる群です。Run 473 行は Linux 本体 1 行と events 8 行が固有です。887 行は通知の排他解除後のトレースで本体 6 行が固有です。
- 案 A は events の inject 一式 (service_linux_events.inject.c:6–147 と .h) を新設先へ移し、初期化だけに依存する本体側のフィクスチャを分離します。イベント失敗・タイマーは Events、通知順序・ログは本体に置き、本体側では events の状態を代替実装で制御します。両側の固有行には補足検査が要ります。案 B は両実装を要するケースを統合テストへ分けます。実際の連携を保つ代わりに T-05/T-06 と同じ例外と計測上の課題が残ります。

##### T-11 は非公開関数も試験対象にできる

`hashtable/hashtableTest/` は 17 ファイル 179 件です。以下は `hashtable…Test.cc` の中間部分と、新設する `hashtable…Test` の対応案です。公開関数の接頭辞は `cplat_hashtable_` です。

- Attach、Config は Create の required_size/create/attach、設定・バッファー取得 (hashtable_create.c:94,134,399,316–377) です。Layout の 45–136 行は required_size 経由で Layout の `hashtable_mgmt_layout/data_region_size` (hashtable_layout.c:132,222)、180,207,356 行は Create のバッファー条件です。
- InsertDirect、Upsert、LifetimeInfinite の更新系は Modify の add/upsert/insert_direct/update/delete/push_deleted/purge_deleted (hashtable_modify.c:390,411,432,673,764,877,920) です。Scan、Generation、Timestamp の読出しは Query の next_record/get_generation/get_timestamp_val (hashtable_query.c:295,408,385) です。
- Resize、Growable の拡張処理は Grow の resize/rebuild_into/compact と内部の拡張処理 (hashtable_grow.c:168,243,299,74–137) です。Validate は validate (hashtable_validate.c:42)、543 行の attach は Create です。
- Guard は 63–159,589,633 行が Modify、200–544 行が Query、669 行は clear (hashtable_grow.c:327) も含みます。More は 67,305 行が Create、336 行が Validate、他は Modify です。無印の hashtableTest と世代・時刻の更新検査も、確認する操作ごとに分けます。
- KeyLength の 50 行などは add_with_key_size (hashtable_modify.c:398) と検索 (hashtable_query.c:54,75) 経由で Key の `hashtable_hash_key/key_equal/key_fits` (hashtable_key.c:28,59,79) を試します。460 行は Validate です。VariableString の 597,672,726 行は Arena の圧縮と空き探索 (hashtable_arena.c:100,409,439)、763 行は Grow です。Validate 433,460,487,518 行も Arena の検証 (304,354) に各 1 行が固有です。
- 案 A は内部の分岐を主題に 8 先へ既存ケースを配分します。KeyLength 全体を Key、VariableString 全体を Arena に置いても、それだけではそれぞれ 5/27 行、6/243 行を失います。案 B は公開操作側に残し、Key、Arena、必要なら Layout に私有ヘッダーから直接呼ぶテストを追加します。外部リンケージがあり inject は不要です。件数は増えますが対象を切り分けられます。

##### T-12 はファイル名だけで分けると読込と配布が混ざる

`string_catalog/stringCatalogFilterSlotTest/` は 11 ファイル 121 件です。以下は `stringCatalogFilter…Test.cc` の中間部分です。製品は `string_catalog/filter/` にあります。

- `filterSlotTest` に Apply、Category、Slot、SlotCompare、SlotConcurrency、Check の 75–329 行、Pattern の 90–306 行、Describe の 192 行を置きます。`cplat_string_catalog_filter_slot_create/apply/check/test/describe_line/format` (filter_slot.c:423,559,582,774,799,914) が入口です。Source の 29–302,603,703 行と LockedSource の 78–230 行も attach、状態取得、再読込 (同:645,693,2488) が主です。
- `filterDescribeTest` は Describe の残り、Check の 356,380,403 行、Pattern の 337 行です。slot_describe_line から 854 行で `string_catalog_filter_describe_record` (filter_describe.c:393) を呼びます。混在引数の判定は同:339 です。
- `filterSourceTest` は Source の 345,393,454,493,548,635,671,772 行と LockedSource の 256–341 行です。`cplat_string_catalog_filter_get_catalog_id/source_publish/source_get_info` (filter_source.c:101,189,294) とヘッダー検査 (78) を試します。548 行は読込の名前ですが、Source に固有 1 行があります。
- TraceOutput の 7 件は生成した `gen/filter_test_trace.c:460,470,490` の create_filter/set_filter/write とスロットの接続です。案 A は接続を Slot に置き、上記の配分を採ります。Describe は 335 行を維持し、Slot は 20/888 行、Source は 1/129 行が外れる試算です。案 B は生成 API 自体の検査を別の `filterTestTraceTest` に分け、読込・照合を Slot に残します。生成物を計測対象とする合意と、Slot・Source の不足分の独立検査が要ります。

##### T-11 と T-12 の補助実装は共有できる

`hashtable_inject.c:13–58` は内部データを参照する通常の補助 C ソースです。`*.inject.c` ではありません。`filter_test_catalog.c:57,62`、`filter_test_context.c:24` も同様です。

- 案 A は各親の専用補助ディレクトリに C ソースを 1 部置き、各先の `ADD_SRCS` から参照します。共有ヘッダーは親へ移します。T-12 の 2 定義、catalog_settings.jsonc、生成規則も共有し、生成を一度に集約して gen の 2 本を各先の依存にします。親の自動走査と並列生成の競合を避ける構成が要ります。
- 案 B は補助 C ソースを各先の直下に複製し、自動収集に任せます。定義と生成規則は共有し、出力だけ各先の gen に分けます。並列生成は独立しますが、複製の同期と生成回数が増えます。両案とも補助ソースは計測されません。

### 継続作業での経緯と対処

- 2026-12-21 (継続案件 261219-porter-test-layout): T-01、T-02、T-05/T-06、T-08 を 10 ディレクトリへ、T-11 と T-12 を新設の 12 ディレクトリへ振り分けました (324 件。既存 300 件と補足 24 件)。Windows で見つかった 2 点 (filterDescribeTest のリンクと、hashtableKeyTest の C4996) を直し、Windows と CI で成功しました。範囲の外で見つけた 2 件 (`file_id.c` の重複指定と、pinnedPromptTest の本番ソースの取り込み) は、`261219-porter-test-layout-backlog.md` の BL-001 と BL-002 に記録しました。

## BL-006 testfw の 4 つのテスト ディレクトリが AC-02 の規則の例外に列挙されていない

### 概要と問題点

- **現状の事象**: 2026-12-07 の受入条件の確認 (作業 4.19) で、全件を走査し直したところ、`framework/testfw/test/src/` の次の 4 ディレクトリが AC-02 の規則に合いませんでした。最終仕様は testfw を「走査で不適合が見つかっていない」としており、例外の列挙にも含めていません。
    - `mockSystemdTest`: `TEST_SRCS` が `mock_systemd_target.c` で、ディレクトリ名と対応しない (mock を試験するための補助のソース)。
    - `exportCheckTest`、`mockInstanceTest`、`testPortTest`: `TEST_SRCS` を持たない。各 `makepart.mk` には、黒箱のテストのため指定しない旨のコメントがある。
- **本来あるべき姿**: 規則の例外 (「TEST_SRCS を空にしない」の例外、カバレッジ以外の目的で `TEST_SRCS` を使う例外) が、testfw のディレクトリを含めて `how-to-test.md` の記載と一致すること。

### 経緯と見送り理由

- **摘出契機**: 作業 4.19 の AC-02 の走査 (委譲先の kiro-cli)。
- **今回の見送り理由**: 4 ディレクトリはこの案件で変更しておらず、例外として扱うか、ディレクトリを `integration/` へ移すかなどの判断が最終仕様から決まらないため。
- **継続作業での経緯と対処**: 2026-12-11: 推進計画 (261211-remaining-backlog-plan) の案件 P07 に割り当てました (状態: 未着手)。

### 影響範囲とリスク

- **影響対象**: `framework/testfw/test/src/` の 4 ディレクトリと、`framework/testfw/docs/how-to-test.md` の例外の記載。
- **放置した場合のリスク**: 規則の走査を機械化した場合に、毎回同じ 4 件が不適合として出ます。

### 推奨される対応策

- **恒久対応案**: `how-to-test.md` の例外の説明に当てはまるかを確かめ、当てはまるなら例外の例として明記します。当てはまらないなら、黒箱のテストを `integration/` の構成へ移します。

### 着手前の調査

2026-12-19 21:36 に、継続案件 261219-porter-test-layout で GPT-6.3-Astra が読み取りだけで調べた結果です (まとめ役が要約せずに転記)。行番号は調査の時点のものです。件数と「固有」の行数は、既存の Linux の results の `*.c.gcov.md` から数えた試算で、移動後の実測ではありません。

#### 判定の根拠

- `framework/testfw/docs/how-to-test.md:5–15,75–85,101,178–199` では、計測と override の対象を `TEST_SRCS` 1 本に限定し、同じ語幹の OS 別実装と共通実装をまとめます。外部の依存実装は `ADD_SRCS`、直下の補助実装は自動収集です。どちらも対象の計測を補えません。
- `app/porter/docs/prompts/current/261205-porter-test-diagnostics-design.md:325–333,338–370,402,728–731` では、主に分岐を試すソースへ移し、override や inject が必要ならその提供元へ移します。振り分け不能または新設先が空なら停止します。共有ヘッダーは親に置き、`INCDIR` で参照します。inject の組は対象側に集約します。ケースの追加・分割や確認内容の変更には AC-03～05 の比較方法の合意が要ります。
- 同名の `-backlog.md:85–89,145–151,178–181` と現行ソースを照合しました。件数は OS 条件を含むテスト定義数です。以下の「固有」は元のディレクトリの既存 Linux `results/<suite.test>/*.c.gcov.md` で、そのケースだけが実行した行です。減少数は各移し先に残るケースの実行行の和集合と元の差です。分岐数や移動後の実測値ではありません。

#### 各テストの調査

現配置は `framework/testfw/test/src/<名前>/<名前>.cc` です。各 makepart.mk のコメントも確認しました。

- `mockSystemdTest:11,33,58` は Mock_systemd の登録と解除 (libsrc/mock_systemd/mock_systemd.cc:11,70)、override と実体への委譲 (mock_systemd_target.c:11,16,28) を検査します。how-to-test.md:189–190 の mock 例外です。現名と指定を維持し、makepart.mk:12 に補助 C を指定する理由を追記します。
- `mockInstanceTest:121–337` は登録、解除、呼び出し中の待機と委譲 (include/mock_instance.h:220,251,354,373,390,458) です。183–185 行のヘッダー例外です。現名のまま空指定の理由を追記します。残課題の記載と異なり、現コメントはリンク指定の説明だけです。両例外とも AC-02 の列挙に追加が必要です。
- `exportCheckTest:8,26` は人工の集合で `testing::expectExportNamesMatch` (libsrc/test_com/export_check.cc:174) を試します。ライブラリ全体の公開表照合ではありません。`testPortTest:109–481` は allocateTestPort(s)、build_candidates、allocate_from (同 testPort.cc:36,49,59,73)、範囲取得 (testPort_linux.cc:36,41、testPort_windows.cc:43) を試します。どちらも実装があり、空指定の例外には該当しません。
- 案 A は両方を `test/src/integration/` へ移し、実ライブラリの検査と独自 main を維持します。計測は増えません。案 B は現名で export_check.cc と、testPort.cc および同語幹の OS 別 2 本をそれぞれ `TEST_SRCS` にします。単体計測が可能ですが test_com との二重定義、内部ヘッダー、子プロセス起動の確認が必要です。

### 継続作業での経緯と対処

- 2026-12-21 (継続案件 261219-porter-test-layout): `exportCheckTest` と `testPortTest` を `test/src/integration/` へ移しました。`mockSystemdTest` と `mockInstanceTest` は `makepart.mk` に例外の理由を書き、`how-to-test.md` の例外の例に加えました。26 件が成功し、Windows と CI でも成功しました。

## BL-007 改名したテストのファイルに、改名の前からある表記の指摘が残る

### 概要と問題点

- **現状の事象**: 作業 4.19 の AC-19 の確認で、この案件で改名した次のファイルに、`text_style_jp.py --mode cpp --dry-run` の指摘が残りました。指摘の行は、いずれも改名の前からある行で、この案件の改名と分割では内容が変わっていません。
    - `app/cplat/test/src/libcplatTest/crt/sysStatTest/sysStatMakedirsTest.cc` 701 行 (dict-no-space-boundary)
    - `app/porter/test/src/cmd/porter-config-checkTest/porter-config-checkTest.cc` 214、270、281、289、295、389、448、450 行 (fullwidth-halfwidth-space)
    - `app/porter/test/src/libporter/potrAuthTest/potrAuthTest.cc` 830、853 行 (dict-no-space-boundary、fullwidth-halfwidth-space)
    - ほかに `app/cplat/test/src/libcplatTest/prompt/pinnedPromptTest/pinnedPromptTest.cc` 2057 行 (dict-no-space-boundary) は、案件 261205-test-tag-placement のコミットで加わった行です。
- **本来あるべき姿**: テストのソースに表記の指摘がないこと。

### 経緯と見送り理由

- **摘出契機**: 作業 4.19 の AC-19 の確認 (委譲先の kiro-cli)。
- **今回の見送り理由**: 指摘の行はテストのコメントで、エビデンス (`results.md`) に出力されます。この案件の目的 (命名と構成の変更で、エビデンスの内容は変えない) と分けて、表記の修正として扱うため。
- **継続作業での経緯と対処**: 2026-12-11: 推進計画 (261211-remaining-backlog-plan) の案件 P06 に割り当てました (状態: 未着手)。

### 影響範囲とリスク

- **影響対象**: 上記の 4 ファイルと、そのエビデンス。
- **放置した場合のリスク**: 表記の一括確認 (`check-all-markdown-style` などの機械的な確認) で、同じ指摘が出続けます。

### 推奨される対応策

- **恒久対応案**: `text_style_jp.py --mode cpp --in-place` で直し、エビデンスの差分が表記だけであることを確かめてコミットします。

### 継続作業での経緯と対処

- 2026-12-21 (継続案件 261219-porter-test-layout): 4 ファイルの表記の指摘 13 件を 0 件にしました。206 件が成功し、エビデンスの差分はコメントと見出しだけです。Windows と CI で成功しました。
