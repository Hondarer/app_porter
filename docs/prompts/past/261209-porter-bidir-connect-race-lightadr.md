<!--
生成元: agree-before-implement スキル
文書種別: 簡易 ADR (lightadr)
最終更新日時: 2026-12-09 18:20:00 JST
最終更新エージェント: claude code (Opus 5.5) / セッション ID: session_01KJc53QX58Mr98Ysb42caFt
稼働 OS: Linux (WSL)
上流文書: `261209-porter-bidir-connect-race-overview.md` (全体管理文書)、`261209-porter-bidir-connect-race-discussion.md` (検討用 Markdown)。削除されている場合があります。
下流文書: `261209-porter-bidir-connect-race-design.md` (最終仕様)。未作成の場合や、削除されている場合があります。
再開手順: このファイルを開いたエージェントは、作業の前に agree-before-implement スキルを読み込んでください。決定 1 件ごとの「決定」は現時点で有効な内容だけを示し、方針変更の推移は「経緯」に記載します。
-->

# 261209 双方向の接続確立の競合 簡易 ADR

## 決定事項一覧

| 決定 ID | 題名 | 最終更新日 | 源泉 |
| --- | --- | --- | --- |
| [LADR-001](#ladr-001-対策をライブラリで行う) | 対策をライブラリで行う | 2026-12-09 | 案件 porter-test-diagnostics の Q-041、2026-12-09 のユーザーの指示 |
| [LADR-002](#ladr-002-受信側で-data-を往復の疎通の証拠として扱う) | 受信側で DATA を往復の疎通の証拠として扱う | 2026-12-09 | Q-001 |
| [LADR-003](#ladr-003-porter-bench-の-p7-の扱い) | porter-bench の p7 の扱い | 2026-12-09 | Q-002、Q-003 |
| [LADR-004](#ladr-004-受入の判定に使う-p7-の反復) | 受入の判定に使う p7 の反復 | 2026-12-09 | Q-004 |

## LADR-001 対策をライブラリで行う

### 背景と課題

porter-bench の p7 が、起動の 15〜20% で登録の未完了により失敗します。原因は、双方向 UDP の通信種別で、先に CONNECTED になった側が送った最初の DATA を、まだ CONNECTED になっていない相手側が破棄することです。

### 得られた事実

- 失敗した起動では、サーバーの接続済みピア数が 4 で、ライブラリの `drop DATA elem while health_alive=0` のトレースが出ていました (案件 porter-test-diagnostics の作業 4.17。一時的な診断のビルド)。
- 失敗率は、Windows の 250 回の反復で起動あたり 15〜20%、Linux で 18% でした。

### 決定

競合はライブラリで解消します。CONNECTED の直後に送る利用者のすべてで、最初の DATA が失われないようにします。対策は、案件 porter-test-diagnostics とは別の案件 (この案件) で行います。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択とコメント | 決定への反映 |
| --- | --- | --- | --- |
| 2026-12-07 | 案件 porter-test-diagnostics の検討用 Markdown の Q-041 | ライブラリを直す (別の案件として起こし、その案件では残課題に記録する)。優先度は高 | 決定を新設 |
| 2026-12-09 06:31 | 対話でのユーザーの指示 | 「BL-004 を対策元に porter の新しい案件を始めて」 | この案件を開始 |

## LADR-002 受信側で DATA を往復の疎通の証拠として扱う

### 背景と課題

双方向 UDP (type 7、type 8) の接続確立は、往復の PING で両端の条件が順に満たされるため、両端が CONNECTED になる時刻がずれます。先に CONNECTED になった側がすぐに送った DATA を、相手側は未接続として破棄し、通番が進むため再送もされません。

### 得られた事実

- 未接続の間、`potr_service_send` は `POTR_ERR_DISCONNECTED` を返すため、相手が DATA を送れるのは相手が CONNECTED のときだけです (`docs/health-check.md` の「接続状態別の実装」)。
- 相手が CONNECTED であることは、相手が自分の PING を受信している (相手の経路の受信状態が NORMAL) ことを含みます (`prod/libsrc/porter/potr_path_event.c` の経路の状態の判定)。
- 破棄は `prod/libsrc/porter/thread/thread_recv_slot.c` の `thread_recv_slot_deliver_payload_elem` で、`health_alive == 0` の間に行われます。
- 機能仕様の `POTR-HEALTH-FUNC-005` は、相手が受信できていないことを通知している経路を、接続していない経路として扱うと定めています。

### 決定

電文の形式は変えません。受信側で、自分が相手の PING を受信している経路 (`path_ping_state` が NORMAL) に相手から有効な DATA が届き、相手がその経路を受信できていないと通知していない (`remote_path_ping_state` が ABNORMAL でない) 場合、その経路の相手の受信状態を NORMAL とみなします。その結果 CONNECTED になる場合は、CONNECTED を通知してから DATA を配送します。対象は type 7 と type 8 です。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択とコメント | 決定への反映 |
| --- | --- | --- | --- |
| 2026-12-09 06:40 | [Q-001](261209-porter-bidir-connect-race-discussion.md#q-001-接続確立の競合を解消する方式) | A: 受信側で、相手の PING を受信している経路に有効な DATA が届いた場合に、往復の疎通の証拠として CONNECTED にしてから配送する。コメントなし | 決定を新設 |

## LADR-003 porter-bench の p7 の扱い

### 背景と課題

対策元の BL-004 は、p7 に送信前の待機を加える案と、失敗時の診断の表示 `server_peer_connected` が誤解を招くことを挙げています。

### 得られた事実

- 同じ通信種別を使う p2 は、送信の前にサーバー側の接続済みピア数を待っています (`prod/src/cmd/porter-bench/porter-bench.cc`)。
- `server_peer_connected` は、登録の応答で初めて分かる `peer_id` で判定するため、`registered=0` のときは必ず 0 になります。

### 決定

p7 には送信前の待機を加えず、ライブラリの対策の確認に使います。p7 の失敗時の診断から `server_peer_connected` を外し、サーバーの接続済みピア数を全体の値として表示します。p7 の振る舞いは変えません。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択とコメント | 決定への反映 |
| --- | --- | --- | --- |
| 2026-12-09 06:40 | [Q-002](261209-porter-bidir-connect-race-discussion.md#q-002-porter-bench-の-p7-に送信前の待機を加えるか) | A: p7 には待機を加えない (ライブラリの対策の確認に使う)。コメントなし | 決定を新設 |
| 2026-12-09 06:40 | [Q-003](261209-porter-bidir-connect-race-discussion.md#q-003-p7-の診断の表示の誤りを直すか) | A: この案件で直す (サーバーの接続済みピア数を全体の値として表示する)。コメントなし | 診断の表示の修正を追加 |

## LADR-004 受入の判定に使う p7 の反復

### 背景と課題

対策の効果は p7 の反復で確かめます。対策の前の失敗率は、起動あたり 15〜20% (Windows)、18% (Linux) でした。

### 得られた事実

- 対策の前の計測は、Windows で 250 回の反復でした。Linux の反復は約 1.5 時間かかりました。
- 対策の前の計測の「250 回」は、5 つの並び (単独、p6 から p7 の同じポートと別のポート、p7 から p7 の同じポートと別のポート) を 50 回ずつ行う手順で、p7 の起動は 350 回です。この案件の反復も同じ手順で行いました。

### 決定

Linux (WSL) と Windows で p7 を 250 回ずつ反復し、失敗が 0 件であることを受入の条件にします。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択とコメント | 決定への反映 |
| --- | --- | --- | --- |
| 2026-12-09 06:40 | [Q-004](261209-porter-bidir-connect-race-discussion.md#q-004-受入の判定に使う-p7-の反復の回数) | A: 両方の OS で 250 回ずつ (対策の前の計測と同じ回数)。コメントなし | 決定を新設 |
