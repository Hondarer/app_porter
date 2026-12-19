<!--
生成元: agree-before-implement スキル
文書種別: 残課題一覧 (backlog)
最終更新日時: 2026-12-19 16:48:01 JST
最終更新エージェント: claude code / セッション ID: session_01KJc53T1R1GDcwNHSVt5a4a
稼働 OS: Linux (WSL)
上流文書: `261219-porter-service-reorganization-overview.md`、`261219-porter-service-reorganization-discussion.md`、`261219-porter-service-reorganization-lightadr.md`、`261219-porter-service-reorganization-design.md` (未作成・削除あり)
下流文書: (この残課題一覧を対策する継続作業の生成物パスを追記。未作成・削除あり)
再開手順: 作業前に agree-before-implement スキル (`SKILL.md`) を読み込んでください (正規のスキル配置先に見つからない場合は、ワークスペースや環境内のパスから探索してください)。「整理状態」が「随時追記中」なら第 3 ゲート前に整理します。残課題を対策する場合は新規案件として開始し、このファイルは削除せず継続作業の進行に合わせて随時更新します。
-->

# 261219 porter サービス再編成 残課題一覧

## 案件の識別

案件名: porter サービス再編成  
作成日: 2026-12-19  
整理状態: 随時追記中

## 残課題一覧

| 課題 ID | 題名 | 区分 | 優先度 / 影響度 | 状態 |
| --- | --- | --- | --- | --- |
| BL-001 | 旧セッションによる UDP の DATA の破棄が通信記録に残らない | 作業中摘出 | 中 | 未着手 |

## BL-001 旧セッションによる UDP の DATA の破棄が通信記録に残らない

### 概要と問題点

- **現状の事象**: UDP の受信で、セッションの採用処理 (`thread_recv_session_adopt`) が旧セッションと判定して DATA を破棄しても、通信記録には破棄の理由が残りません。受信の記録点は検証の通過 (`POTR_TRACE_RESULT_OK`) を記録した後 (`prod/libsrc/porter/thread/potr_recv_thread.c:787`) に種別ごとの処理を呼び、採用処理が 0 を返した分岐 (`prod/libsrc/porter/thread/thread_recv_dispatch.c:136-139`) は理由を記録せずに戻ります。`POTR_TRACE_DISCARD_SESSION` を記録するのは、相手を特定できない場合 (`potr_recv_thread.c:374-375`) と TCP の判定 (`potr_recv_thread.c:940`) だけです。
- **本来あるべき姿**: 受信したパケットを破棄した場合は、通信記録に破棄の理由が残り、通信記録だけで原因を特定できること。

### 経緯と見送り理由

- **摘出の契機**: 設計前の確認 U-01 (マルチキャストの試験記録の再実行、2026-12-19 16:48) で、受信役 C が A2 を旧セッションとして破棄したことを GDB で確かめましたが、5 回とも A2 の受信の記録は `POTR_TRACE_RESULT_OK` で、`POTR_TRACE_DISCARD_SESSION` は 0 件でした。結果は対策元の残課題一覧 (`261218-porter-service-reorganization-backlog.md`) の BL-002 の「着手前の調査」に記録しています。
