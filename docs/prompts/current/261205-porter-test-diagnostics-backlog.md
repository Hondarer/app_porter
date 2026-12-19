<!--
生成元: agree-before-implement スキル
文書種別: 残課題一覧 (backlog)
最終更新日時: 2026-12-11 07:50:06 JST
最終更新エージェント: claude code (Opus 5.5、セッション c-mod-main-wsl)
稼働 OS: Linux (WSL)
上流文書: `261205-porter-test-diagnostics-overview.md` (全体管理文書)、`261205-porter-test-diagnostics-design.md` (最終仕様)、`261205-porter-test-diagnostics-discussion.md` (検討用 Markdown)、`261205-porter-test-diagnostics-lightadr.md` (簡易 ADR)。いずれも削除されている場合があります。
下流文書: BL-001、BL-002、BL-003、BL-005、BL-006、BL-007 の継続作業: `261219-porter-test-layout-overview.md` (全体管理文書)、`261219-porter-test-layout-discussion.md` (検討用 Markdown)。 この残課題一覧を対策する継続作業が開始された場合は、その全体管理文書・検討用 Markdown・最終仕様・残課題一覧のパスを追記します。未作成の場合や、削除されている場合があります。 BL-004 の継続作業: `261209-porter-bidir-connect-race-overview.md` (全体管理文書)、`261209-porter-bidir-connect-race-discussion.md` (検討用 Markdown)、`261209-porter-bidir-connect-race-design.md` (最終仕様)。 推進計画 (261211-remaining-backlog-plan): `../../../../general/docs/prompts/current/261211-remaining-backlog-plan-overview.md` (全体管理文書)、`../../../../general/docs/prompts/current/261211-remaining-backlog-plan-design.md` (最終仕様)。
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
| BL-001 | packetEmissionTest の再構成 (T-15) が振り分けの規則で決まらない | 作業中摘出 | 中 | 検討中 (継続案件 261219-porter-test-layout) |
| BL-002 | porter-testTest の新設 (T-19) に必要な mock_porter の mock がない | 作業中摘出 | 中 | 検討中 (継続案件 261219-porter-test-layout) |
| BL-003 | ルートの app の再構成 (T-10、T-16、T-17、T-18) が振り分けの規則で決まらない | 作業中摘出 | 中 | 検討中 (継続案件 261219-porter-test-layout) |
| BL-005 | cplat の再構成 (T-01、T-02、T-05、T-06、T-08、T-11、T-12) が振り分けの規則で決まらない | 作業中摘出 | 中 | 検討中 (継続案件 261219-porter-test-layout) |
| BL-004 | 双方向の通信種別で、自端が CONNECTED になっても相手側が DATA を受け付けず、最初の送信が破棄される (porter-bench の p7 の失敗) | 作業中摘出 | 高 | 対策済み (継続案件 `261209-porter-bidir-connect-race`) |
| BL-006 | testfw の 4 つのテスト ディレクトリが AC-02 の規則の例外に列挙されていない | 作業中摘出 | 低 | 検討中 (継続案件 261219-porter-test-layout) |
| BL-007 | 改名したテストのファイルに、改名の前からある表記の指摘が残る | 作業中摘出 | 低 | 検討中 (継続案件 261219-porter-test-layout) |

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
