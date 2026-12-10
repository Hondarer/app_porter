<!--
生成元: agree-before-implement スキル
文書種別: 全体管理文書 (overview)
最終更新日時: 2026-12-09 18:20:04 JST
最終更新エージェント: claude code (Opus 5.5) / セッション ID: session_01KJc53QX58Mr98Ysb42caFt
稼働 OS: Linux (WSL)
上流文書: 対策元の残課題一覧 `261205-porter-test-diagnostics-backlog.md` (BL-004)。削除されている場合があります。
下流文書: `261209-porter-bidir-connect-race-discussion.md` (検討用 Markdown)、`261209-porter-bidir-connect-race-lightadr.md` (簡易 ADR)、`261209-porter-bidir-connect-race-design.md` (最終仕様)、`261209-porter-bidir-connect-race-backlog.md` (残課題一覧)。未作成の場合や、削除されている場合があります。
再開手順: このファイルを開いたエージェントは、作業の前に agree-before-implement スキルを読み込んでください。この文書と、ユーザーが編集した最新の検討用 Markdown を読み直し、作業 WBS の `← **CURRENT**` の項目から再開します。最終更新エージェントのセッション情報や稼働 OS・最終更新日時が参照可能であれば再開時のコンテキストや環境差分の把握に利用し、別エージェントや別環境・別 OS からの引き継ぎ、担当変更によりセッションが見つからない場合も異常とせず、文書の記載から継続してください。`← **CURRENT**` の項目は処理が中止された項目である場合があり、どこまで進んでいたかは文書だけでは分かりません。対象成果物の内容を確認して実施済みの範囲を特定してから、作業を再開してください。`← **CURRENT**` がなく、作業 WBS がすべて完了 (✅) であれば、この案件の合意フローは完了しています。
-->

# 261209 双方向の接続確立の競合 全体管理

この文書は、案件の識別、作業 WBS、対象範囲、確認状況、経緯を管理します。質問と回答の本文は検討用 Markdown (`261209-porter-bidir-connect-race-discussion.md`) に、決定事項は簡易 ADR (`261209-porter-bidir-connect-race-lightadr.md`) に記載し、この文書には重複して記載しません。

## 案件の識別

検討 ID: `261209-porter-bidir-connect-race`

検討用 Markdown の版: 2

状態: 完了 (2026-12-09、第 3 ゲート通過。ユーザーが対話で成果物を承認)

## 作業 WBS と進捗管理

この案件の作業 WBS です。小項目 (末端項目) 1 件ごとに、着手直前 (🔁️ への更新と `← **CURRENT**` の付け替え) と完了直後 (✅ への更新と親項目の状態の再判定) に、この文書を更新します。決定事項は簡易 ADR へ、見送りの決定や範囲外の気付きは残課題一覧へ、生じた時点で記録します。対策元の残課題一覧 (`261205-porter-test-diagnostics-backlog.md` の BL-004) の状態と経緯も、進行の各段階で更新します。

凡例: ⏸️ 未着手、🔁️ 実施中、🚫 ブロック中、⚠️ 要注意、✅ 完了。現在取り組んでいる項目の末尾に `← **CURRENT**` を付けます。

- ✅ 1. 検討用 Markdown のための情報収集と質問の実施
    - ✅ 1.1. 前提条件と要求事項の調査 (接続確立の手順、DATA の破棄の箇所、機能仕様の死活監視の要件。対策元 BL-004 の状態を「検討中」へ更新)
    - ✅ 1.2. 課題・論点の抽出と確認項目 ([Q-001](261209-porter-bidir-connect-race-discussion.md#q-001-接続確立の競合を解消する方式) から [Q-004](261209-porter-bidir-connect-race-discussion.md#q-004-受入の判定に使う-p7-の反復の回数)) の作成
    - ✅ 1.3. Q&A ターンごとのユーザー回答の受付と記録 (2026-12-09 06:40 Q-001 から Q-004 をすべて推奨の A で回答、コメントなし)
    - ✅ 1.4. 回答に基づく前提・制約の検証、簡易 ADR への決定事項の反映、WBS の見直し (対策元 BL-004 へ合意方針を反映) (LADR-002 から LADR-004 を新設。対策元 BL-004 に方針を追記。WBS の見直しは不要)
- ✅ 2. 前提合意と残懸念の解消 (第 1 ゲート: 最終仕様作成への着手)
    - ✅ 2.1. 全論点に対する未解決事項および質問の解消確認 (未回答・未解決の Q なし。観点はすべて確認済み)
    - ✅ 2.2. 方針・前提条件の合意確定 (LADR-001 から LADR-004 が各 Q の回答とユーザーの指示に一致)
- ✅ 3. 最終決定事項 (最終仕様) の作成と承認の受付
    - ✅ 3.1. `261209-porter-bidir-connect-race-design.md` の作成 (対策元 BL-004 へ確定方針を反映し、状態を「対応中」へ) (06:42 作成。切断の後の扱いは、FIN、REJECT、容量超過、タイムアウトのコードで受信状態が UNDEFINED に戻ることを確かめて記載)
    - ✅ 3.2. 最終仕様における受入条件と整合性の確認 (AC-01 から AC-08 が LADR-001 から LADR-004 と対応)
    - ✅ 3.3. 対話セッションにおける最終仕様の承認の受付 (第 2 ゲート) (2026-12-09 ユーザーが対話で「承認」と回答)
- ✅ 4. 承認された最終仕様に従った作業の実施 (Q の回答に応じて見直す)
    - ✅ 4.1. ライブラリの対策 (`prod/libsrc/porter/` の受信の処理と経路の状態の判定) (thread_recv_session.c と .h に thread_recv_infer_remote_path_state_from_data を新設し、thread_recv_window_accept_outer から DATA の受け付けの後、配送の前に呼ぶ。ライブラリのビルド rc=0、.warn なし、clang-format、check_c_topdown、check_c_blank_lines、text_style_jp の指摘 0 (thread_recv_window.c の既存の「すでに」2 か所も規則どおり直した))
    - ✅ 4.2. ライブラリの単体テスト (`test/src/libporter/` の該当するディレクトリ) (kiro opus (bcr42) へ委譲) (kiro opus (bcr42) の結果待ち) (kiro opus (bcr42): threadRecvWindowConnectTest.cc を新設し 6 件 (type 7 と 8 の判定、ABNORMAL、自分が未受信、接続済み、片方向)。make test 24/24、.warn なし、clang-format とテストのコメントの検査の指摘 0。配送の関数はこのディレクトリでは mock のため、破棄は mock の既定動作で製品と同じ条件を再現して確かめる)
    - ✅ 4.3. porter-bench の p7 の変更 (Q-002、Q-003 の回答による) (4.2 の委譲と並行) (失敗時の表示から server_peer_connected を外し、server_connected_peers と clients を 1 行で表示。pending の判定は不変。porter-bench のビルド rc=0、.warn なし、clang-format と空行の検査で新しい指摘なし)
    - ✅ 4.4. 正本ドキュメントの更新 (`docs/health-check.md`、`docs/sequence-bidir.md`、機能仕様 `docs/functional-spec/health.md` など) とコード コメント (正本ドキュメント 3 本を agy (bcr44) へ委譲) (agy (bcr44): health-check.md (発火条件、手順 5、type 7 と 8 の CONNECTED 前、実装箇所)、sequence-bidir.md (1:1 と N:1 の接続の図。N:1 の古い記載を PING でピアを生成する形に修正)、functional-spec/health.md (POTR-HEALTH-FUNC-012 と説明)。text_style_jp の指摘 0、check_functional_spec.py 合格 (porter 163 件))
    - ✅ 4.5. 局所テストと機械的検証 (porter の該当するディレクトリの make と make test、clang-format、text_style_jp など) (porter の test/libsrc と test 全体を Linux でビルドとテスト: rc=0、57 ディレクトリ、合計 1000 件、失敗 0。内容のある .warn なし)
    - ✅ 4.6. Windows の確認 (Windows 側のセッションへの依頼) と CI (コミットと push、c-mod-win への依頼、CI) (Windows (c-mod-win): ルート 2d2b00a0 で cplat/prod、porter の libsrc、porter-bench、test/libsrc の make rc=0、threadRecvWindowTest 24/24 (新しい 6 件を含む)、warning C/LNK なし。CI 48181427285 の完了待ち) (CI 48181427285 (ルート 2d2b00a0): 全ジョブ成功 (ol8、ol9、ol10、Windows、docs、verify-gen、warnings-summary、deploy-pages)、注釈なし、警告のアーティファクトなし)
    - ✅ 4.7. p7 の反復 (Linux と Windows。回数は Q-004 の回答による) (Linux は /tmp/claude-1000/s/658234947632/scratchpad/p7loop2 で 07:56 開始 (並行して 4.6 の Windows の確認と CI)) (Linux: 07:56〜09:25、5 つの並び × 50 回で p7 の起動 350 回 (p6 100 回)、失敗 0、全起動で CSV を出力、[P7] の失敗の行なし。Windows は c-mod-win の結果待ち) (Linux: 07:56〜09:25、p7 の起動 350 回 (5 つの並び × 50 回)、失敗 0。Windows (c-mod-win): 同じ手順で p7 の起動 350 回、失敗 0 (p6 の 100 回も失敗 0、平均 16.6 秒、最大 35.4 秒)。両 OS とも全起動で CSV を出力)
    - ✅ 4.8. 受入条件への適合確認 (AC-01 から AC-08 すべて合格 (「反映と検証の記録」))
    - ✅ 4.9. 簡易 ADR の最終確認 (LADR-001 から LADR-004 が実装と一致することを確認。LADR-004 に、250 回の反復の手順 (p7 の起動は 350 回) を事実として追記)
    - ✅ 4.10. 残課題一覧の再構築と整理 (対策元 BL-004 の最終状態の確定) (残課題一覧を整理済みに (BL-001 testfw の署名の計算のメモリ)。対策元 BL-004 を「対策済み」にし、完了の経緯を記録)
- ✅ 5. 成果物の承認の受付 (第 3 ゲート)
    - ✅ 5.1. 成果物・検証結果・残課題の提示 (2026-12-09 18:25 対話で提示)
    - ✅ 5.2. 対話セッションにおける成果物の承認の受付 (2026-12-09 ユーザーが対話で「成果を承認」と回答)

## 対象と参照資料

対象成果物: `app/porter` のライブラリ (`prod/libsrc/porter/`)、その単体テスト、porter-bench (`prod/src/cmd/porter-bench/`)、正本ドキュメント

今回の対象範囲: 双方向 UDP の通信種別 (type 7 `UNICAST_BIDIR`、type 8 `UNICAST_BIDIR_N1`) で、先に CONNECTED になった側が送った最初の DATA を相手側が破棄する競合の解消。TCP (type 9、10) は、DATA の前に経路状態の PING を同じストリームへ書き込むため対象外です。片方向 (type 1〜6) は、最初の有効な DATA で CONNECTED になるため対象外です。

書き込み可能な検討文書: この文書、検討用 Markdown (`261209-porter-bidir-connect-race-discussion.md`)、簡易 ADR (`261209-porter-bidir-connect-race-lightadr.md`)、残課題一覧 (`261209-porter-bidir-connect-race-backlog.md`)、対策元の残課題一覧 (`261205-porter-test-diagnostics-backlog.md`)

参照資料と版 (porter 470c20ad 以降の main):

- `docs/health-check.md` の「回線確立 (CONNECTED) 検出」と「接続状態別の実装」
- `docs/functional-spec/health.md` (`POTR-HEALTH-FUNC-003`、`POTR-HEALTH-FUNC-005`)
- `prod/libsrc/porter/thread/thread_recv_slot.c` (`thread_recv_slot_deliver_payload_elem`)
- `prod/libsrc/porter/potr_path_event.c` (経路の状態の判定)
- `prod/src/cmd/porter-bench/porter-bench.cc` (`run_p7`)
- 案件 porter-test-diagnostics の Q-041 の回答 (ライブラリを直す)

## 観点別の確認

| 観点 | 状態 | 根拠・関連 Q |
| --- | --- | --- |
| 目的・利用者 | 確認済み | 対策元 BL-004 と、案件 porter-test-diagnostics の Q-041 (CONNECTED の直後に送る利用者の最初の DATA を失わない。ライブラリで直す) |
| 範囲・境界 | 確認済み | [Q-002](261209-porter-bidir-connect-race-discussion.md#q-002-porter-bench-の-p7-に送信前の待機を加えるか)、[Q-003](261209-porter-bidir-connect-race-discussion.md#q-003-p7-の診断の表示の誤りを直すか) (ライブラリと p7 の境界) |
| 入力・根拠 | 確認済み | 参照資料の節のとおり。原因は BL-004 の診断のビルドで確定済み |
| 整合性・依存関係 | 確認済み | [Q-001](261209-porter-bidir-connect-race-discussion.md#q-001-接続確立の競合を解消する方式) (電文の互換、機能仕様 `POTR-HEALTH-FUNC-005` との整合) |
| 実現性・例外 | 確認済み | [Q-001](261209-porter-bidir-connect-race-discussion.md#q-001-接続確立の競合を解消する方式) (REJECT や通知キューの容量超過の後は、自分の経路の受信状態が NORMAL でなくなるため判定から外れる。細部は既存の規則から一意に決まり、最終仕様で定める) |
| 受入条件・検証 | 確認済み | [Q-004](261209-porter-bidir-connect-race-discussion.md#q-004-受入の判定に使う-p7-の反復の回数) |

## 質問一覧

各 Q の本文は検討用 Markdown にあります。

| Q-ID | 論点 | 状態 | 依存・関連 | 反映先の決定 |
| --- | --- | --- | --- | --- |
| [Q-001](261209-porter-bidir-connect-race-discussion.md#q-001-接続確立の競合を解消する方式) | 接続確立の競合を解消する方式 | 解決済み | なし | LADR-002 |
| [Q-002](261209-porter-bidir-connect-race-discussion.md#q-002-porter-bench-の-p7-に送信前の待機を加えるか) | porter-bench の p7 に送信前の待機を加えるか | 解決済み | Q-001、Q-004 | LADR-003 |
| [Q-003](261209-porter-bidir-connect-race-discussion.md#q-003-p7-の診断の表示の誤りを直すか) | p7 の診断の表示の誤りを直すか | 解決済み | Q-002 | LADR-003 |
| [Q-004](261209-porter-bidir-connect-race-discussion.md#q-004-受入の判定に使う-p7-の反復の回数) | 受入の判定に使う p7 の反復の回数 | 解決済み | Q-002、Q-003 | LADR-004 |

## 対象成果物と合意版

最終決定事項 (最終仕様) の設計書: `261209-porter-bidir-connect-race-design.md`

検討用 Markdown の合意版 (第 1 ゲート): 版 2 (2026-12-09 06:41)

最終仕様 (design.md) の合意版 (第 2 ゲート): 2026-12-09 06:43 の版 (06:58 にユーザーが対話で「承認」と回答)

更新予定の成果物: 最終仕様の「対象」の表のとおり

受入条件: 最終仕様の「受入条件」(AC-01 から AC-08)

## 経緯

| 日時 (JST) | 出来事 | 内容・参照先 |
| --- | --- | --- |
| 2026-12-09 06:33 | 案件の開始 | ユーザーの指示 (BL-004 を対策元に porter の新しい案件を始める) により、全体管理文書、検討用 Markdown、簡易 ADR を作成。対策元 BL-004 の状態を「検討中」へ更新 |
| 2026-12-09 06:40 | Q&A の回答 | Q-001 から Q-004 が解決済み。簡易 ADR に LADR-002 から LADR-004 を新設 |
| 2026-12-09 06:41 | 第 1 ゲートの通過 | 未解決の Q と観点がなく、最終仕様の作成に着手 |
| 2026-12-09 06:43 | 最終仕様の作成 | `261209-porter-bidir-connect-race-design.md` を作成し、第 2 ゲートの承認を求める |
| 2026-12-09 07:50 | 範囲外の気付きの記録 | 局所テストの実行中に、testfw の署名の計算が mock のライブラリ (最大約 2.8 GB) を丸ごとメモリへ読むことを発見。ユーザーの指示で `261209-porter-bidir-connect-race-backlog.md` の BL-001 に記録 |
| 2026-12-09 06:58 | 第 2 ゲートの通過 | ユーザーが対話で最終仕様を「承認」。作業 4.1 に着手 |
| 2026-12-09 07:55 | コミットと push | porter `9847346` (案件の文書)、`71db979` (対策、テスト、文書、p7 の表示)、ルート `2d2b00a0`。CI 48181427285 を起動し、Windows 側のセッションへ確認を依頼 |
| 2026-12-09 09:25 | p7 の反復 (Linux) | 350 回で失敗 0 |
| 2026-12-09 | Windows の確認 | Windows 側のセッションから、make と make test の合格と、p7 の 350 回で失敗 0 の報告 |
| 2026-12-09 18:15 | CI の確認と受入条件の確認 | CI の全ジョブの成功を確認し、AC-01 から AC-08 の合格を「反映と検証の記録」に記録 |
| 2026-12-09 18:17 | 記録の時刻の訂正 | Q&A の回答、第 1 ゲート、最終仕様の作成、案件の開始の時刻が、対話の記録の時刻と異なっていたため訂正 (例: 最終仕様の作成は 07:25 と記載していたが、実際は 06:42) |
| 2026-12-09 18:20 | 第 3 ゲートの通過 | ユーザーが対話で「成果を承認」。案件を完了。残課題一覧の BL-001 が未着手のため、文書は current に置く |

## 反映と検証の記録

### 対応箇所

| 成果物 | コミット (porter) | 内容 |
|---|---|---|
| `prod/libsrc/porter/thread/thread_recv_session.c`、`.h` | `71db979` | 判定の関数 `thread_recv_infer_remote_path_state_from_data` を追加 (Doxygen は宣言側) |
| `prod/libsrc/porter/thread/thread_recv_window.c` | `71db979` | `thread_recv_window_accept_outer` から、DATA の受け付けの後、配送の前に判定の関数を呼ぶ |
| `test/src/libporter/threadRecvWindowTest/threadRecvWindowConnectTest.cc` | `71db979` | 最終仕様の 6 観点のテスト |
| `prod/src/cmd/porter-bench/porter-bench.cc` | `71db979` | p7 の失敗時の表示 |
| `docs/health-check.md`、`docs/sequence-bidir.md`、`docs/functional-spec/health.md` | `71db979` | 正本ドキュメントの更新と `POTR-HEALTH-FUNC-012` |

ルートの参照の更新は `2d2b00a0` です。

### 受入条件の確認

| ID | 結果 | 根拠 |
|---|---|---|
| AC-01 | 合格 | `threadRecvWindowConnectTest` の type 7 と type 8 の判定のテストが、Linux と Windows で合格 (通知の順序は経路の CONNECTED、CONNECTED、DATA) |
| AC-02 | 合格 | 同じテストの ABNORMAL と、自分が未受信の場合のテストが合格 |
| AC-03 | 合格 | Linux の porter のテスト全体 (57 ディレクトリ、1000 件) で失敗 0。CI の ol8、ol9、ol10、Windows が成功 |
| AC-04 | 合格 | p7 の起動 350 回 (5 つの並び × 50 回) で、Linux と Windows ともに失敗 0 (変更前は Windows で 15% から 20% が失敗) |
| AC-05 | 合格 | ソースから `server_peer_connected` を外したことを確認。期限だけを 1 ms にした一時的な複製 (作業用の一時ディレクトリでビルド。製品のソースは変更しない) を起動し、`[P7]   server_connected_peers=4 clients=4` の行と、`server_peer_connected` のないクライアントの行が出ることを確認 |
| AC-06 | 合格 | 正本ドキュメント 3 本を更新し、`check_functional_spec.py` が合格 (porter の要件 163 件) |
| AC-07 | 合格 | Linux の局所テストと、Windows 側のセッションでの make と make test が合格。内容のある `.warn` なし。clang-format、`check_c_topdown.py`、`check_c_blank_lines.py` (新しい指摘なし)、`text_style_jp.py`、`check_test_comments.py` の指摘なし |
| AC-08 | 合格 | CI 48181427285 の全ジョブが成功し、注釈と警告のアーティファクトなし |

### 未完了項目

なし。範囲外の気付き (testfw の署名の計算のメモリ) は、残課題一覧の BL-001 に記録しています。
