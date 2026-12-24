<!--
生成元: agree-before-implement スキル
文書種別: 残課題一覧 (backlog)
最終更新日時: 2026-12-24 21:18:38 JST
最終更新エージェント: claude code のサブエージェント / セッション ID: session_01KJc53TUGH5Ji1XgS4Kgsn6
稼働 OS: Linux (WSL)
上流文書: `261220-porter-session-state-reset-overview.md`、`261220-porter-session-state-reset-design.md`、`261220-porter-session-state-reset-discussion.md`、`261220-porter-session-state-reset-lightadr.md` (削除あり)
下流文書: (この残課題一覧を対策する継続作業の生成物パスを追記。未作成・削除あり)
再開手順: 作業前に agree-before-implement スキル (`SKILL.md`) を読み込んでください (正規のスキル配置先に見つからない場合は、ワークスペースや環境内のパスから探索してください)。「整理状態」が「随時追記中」なら第 3 ゲート前に整理します。残課題を対策する場合は新規案件として開始し、このファイルは削除せず継続作業の進行に合わせて随時更新します。
-->

# 261220 porter の UDP セッション更新 残課題一覧

## 案件の識別

案件名: porter の UDP セッション更新  
作成日: 2026-12-20  
整理状態: 整理済み

## 残課題一覧

根拠のパスは `app/porter` からの相対パスです。行番号は `app/porter` のコミット `72e4e11` (`fcc6e86` でも同じ) のものです。

| 課題 ID | 題名 | 区分 | 優先度 / 影響度 | 状態 |
| --- | --- | --- | --- | --- |
| BL-001 | 流量制御で受け入れを拒否した UDP の DATA と PING が受信記録で OK になる | 検討時見送り | 中 | 対応済み |
| BL-002 | 追跡中でないセッションの FLOW_CONTROL を無視しても受信記録が OK になる | 作業中摘出 | 低 | 対応済み |

## BL-001 流量制御で受け入れを拒否した UDP の DATA と PING が受信記録で OK になる

### 概要と問題点

- **現状の事象**: 通知キューの容量超過で切断した相手から DATA または PING が届くと、振り分け関数 `thread_recv_dispatch_packet` は採用判定の前に入力を破棄します (`prod/libsrc/porter/thread/thread_recv_dispatch.c:127-137`)。このとき受信記録には `POTR_TRACE_RESULT_OK` が残り、破棄したことも理由も記録されません。対象は 1 対 1 のサービス用スロットと、N 対 1 で登録済みのピアです。一方、N 対 1 で未登録の相手を同じ理由で拒否した場合は `POTR_TRACE_DISCARD_REFUSED` を記録します (`prod/libsrc/porter/thread/potr_recv_thread.c:314-320`)。同じ理由の破棄でも、経路によって記録値が異なります。
- **本来あるべき姿**: 受け入れを拒否している相手からの入力を破棄した場合は、経路によらず `POTR_TRACE_DISCARD_REFUSED` を 1 件記録し、`POTR_TRACE_RESULT_OK` を記録しないこと。`POTR-TRACE-FUNC-028` (`docs/functional-spec/trace.md:54`) の「破棄した場合は理由を追えるようにします」を満たします。

### 経緯と見送り理由

- **摘出契機**: 前提検討時に見送り。[Q-015](261220-porter-session-state-reset-discussion.md#q-015-流量制御による拒否の扱い) で、採用判定より先に流量制御で拒否した場合の記録を今回修正するかを確かめ、A (別の課題として扱う) が選ばれました (LADR-001)。
- **今回の見送り理由**: スコープ外です。今回の案件は、採用判定で旧セッションと判明した入力の記録 (BL-001 の対策元) と、断片の初期化に範囲を限りました。拒否中と解除後の両方の確認が必要になるため、別の課題としました。
- **継続作業での経緯と対処**: 2026-12-24 に、`261212-porter-packet-trace` の Q-149 の回答 (A) により、その案件で対策することになりました (LADR-017)。porter の 979f44a で直し、記録する値と、記録が 1 件だけであることを `threadRecvDispatchTest` などで確かめました。

### 影響範囲とリスク

- **影響対象**: `thread_recv_dispatch.c` の拒否の分岐、`potr_internal_flow_control_refused` を使う UDP の双方向の種別 (1 対 1 と N 対 1) の受信記録、単体テスト `test/src/libporter/threadRecvDispatchTest/threadRecvDispatchTest.cc` の `stale_ping_and_fin_and_refused_data` (拒否した DATA の期待値を `POTR_TRACE_RESULT_OK` としている。227、241-244 行)。
- **放置した場合のリスク**: 通知キューの容量超過の後に受信が止まったように見える障害で、受信記録では入力を受け入れたように見え、拒否による破棄を追えません。N 対 1 の未登録の相手とは記録値が異なるため、記録を集計する利用者が理由を取り違えるおそれがあります。

### 推奨される対応策

- **恒久対応案**: 拒否の分岐で記録する値を `POTR_TRACE_DISCARD_REFUSED` に変え、受信 1 件につき 1 件の記録を保ちます。`stale_ping_and_fin_and_refused_data` の期待値を変え、拒否中は破棄 1 件、解除後は採用判定に進むことを確かめるテストを加えます。サービス再編成でピアごとの受信処理に移す場合は、その変更と同時に扱うか、先に独立して直すかを継続案件で決めます。BL-002 と同じ関数の記録値の見直しのため、まとめて扱うことを推奨します。
- **参考情報**: [Q-015](261220-porter-session-state-reset-discussion.md#q-015-流量制御による拒否の扱い)、[簡易 ADR の LADR-001](261220-porter-session-state-reset-lightadr.md#ladr-001-対策の時期と範囲)、`prod/include_internal/porter/trace/trace_point.h:63-67`、`app/porter` のコミット `72e4e11`。

## BL-002 追跡中でないセッションの FLOW_CONTROL を無視しても受信記録が OK になる

### 概要と問題点

- **現状の事象**: 振り分け関数 `thread_recv_dispatch_packet` は、FLOW_CONTROL を受けると先に `POTR_TRACE_RESULT_OK` を記録し、その後で追跡中のセッションと一致するかを調べます (`prod/libsrc/porter/thread/thread_recv_dispatch.c:93-114`)。一致しない場合 (相手のセッションが未知の場合と、開始時刻または ID が異なる場合) は、コメントのとおり入力を破棄しますが、受信記録は OK のままです。FLOW_CONTROL は採用判定 (`thread_recv_session_adopt`) を通らないため、今回の対策の対象外でした。
- **本来あるべき姿**: 追跡中でないセッションの FLOW_CONTROL を破棄した場合は、`POTR_TRACE_DISCARD_SESSION` (採用していないセッションからの入力。`trace_point.h:63-64`) を 1 件記録し、反映した場合だけ `POTR_TRACE_RESULT_OK` を記録すること。

### 経緯と見送り理由

- **摘出契機**: 作業 WBS の 4.10 (受入条件との照合) で、振り分け関数の全分岐の記録値を確かめた際に見つかりました。
- **今回の見送り理由**: 承認された最終仕様は、記録の対象を採用判定が 0 を返した DATA、PING、FIN、REJECT とし、「既存の採用判定を通らない経路に判定を追加しません」と定めています ([Q-003](261220-porter-session-state-reset-discussion.md#q-003-破棄理由を記録するパケット)、LADR-002)。FLOW_CONTROL は採用判定ではなくセッションの一致で判断するため、範囲外です。
- **継続作業での経緯と対処**: 2026-12-24 に、`261212-porter-packet-trace` の Q-149 の回答 (A) により、その案件で対策することになりました (LADR-017)。porter の 979f44a で直し、記録する値と、記録が 1 件だけであることを `threadRecvDispatchTest` などで確かめました。

### 影響範囲とリスク

- **影響対象**: `thread_recv_dispatch.c` の FLOW_CONTROL の分岐、振り分け関数で FLOW_CONTROL を処理する UDP の種別と役割 (追跡中の相手からの要求と解除を受ける双方向の種別、マルチキャストとブロードキャストの送信者から監視対象の一覧を受ける受信者) の受信記録。片方向の送信者は振り分け関数を通らない (`prod/libsrc/porter/thread/potr_recv_thread.c:773-779`) ため対象外です。
- **放置した場合のリスク**: 相手の再起動の前後で送出上限の要求や解除が反映されない場合に、受信記録では受け入れたように見え、原因を追えません。影響は記録だけで、送受信の動作は変わりません。

### 推奨される対応策

- **恒久対応案**: セッションの一致を調べてから記録するよう順序を変え、不一致は `POTR_TRACE_DISCARD_SESSION`、一致は `POTR_TRACE_RESULT_OK` を 1 件記録します。未知のセッション、開始時刻が異なる場合、ID が異なる場合、一致する場合の記録値と、流量制御の関数の呼び出しの有無を確かめるテストを `threadRecvDispatchTest` に加えます。BL-001 とまとめて扱うことを推奨します。
- **参考情報**: [Q-003](261220-porter-session-state-reset-discussion.md#q-003-破棄理由を記録するパケット)、[簡易 ADR の LADR-002](261220-porter-session-state-reset-lightadr.md#ladr-002-旧セッションの破棄の記録)、`docs/functional-spec/trace.md:54` (`POTR-TRACE-FUNC-028`)。
