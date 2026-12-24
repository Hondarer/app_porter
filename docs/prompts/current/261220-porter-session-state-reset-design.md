<!--
生成元: agree-before-implement スキル
文書種別: 最終仕様 (design)
最終更新日時: 2026-12-24 13:48:01 JST
最終更新エージェント: claude code / セッション ID: session_01KJc53T1R1GDcwNHSVt5a4a
稼働 OS: Linux (WSL)
上流文書: `261220-porter-session-state-reset-overview.md`、`261220-porter-session-state-reset-discussion.md`、`261220-porter-session-state-reset-lightadr.md` (削除あり)
再開手順: 作業前に agree-before-implement スキル (`SKILL.md`) を読み込んでください (正規のスキル配置先に見つからない場合は、ワークスペースや環境内のパスから探索してください)。上流の `overview.md` がある場合はそこから進行位置を確認し、なければ単体の最終仕様として扱います。
-->

# 261220 porter の UDP セッション更新 最終仕様

## 再編成に先立って現行 UDP の受信処理を修正する

旧セッションのパケットを破棄した場合は、受信記録に破棄理由を残します。  
新しいセッションを採用するときは、前の通信で受信した未完の断片を破棄します。  
同じセッションを継続するときは、受信済みの断片に後続の断片を結合します。

対象はユニキャスト、マルチキャスト、ブロードキャストの各通常モードと RAW モード、および双方向ユニキャストの 1 対 1 と N 対 1 です。  
両方の修正をサービス再編成から分離し、ピアごとの受信処理に移行する前に実施します。  
TCP の受信記録と接続単位の初期化は変更しません。

以下のパスは `app/porter/` を起点とします。  
ファイル名だけで示す C ソースとヘッダーは `prod/libsrc/porter/thread/` 配下にあります。

## 採用判定の結果を受信 1 件につき 1 件記録する

### 旧セッションとして破棄した入力には本文を残さない

通信記録が有効な場合、`thread_recv_session_adopt` が 0 を返した入力には `POTR_TRACE_DISCARD_SESSION` を 1 件記録します。  
同じ入力の `POTR_TRACE_RESULT_OK` は 0 件とし、本文を保存する設定でも破棄した入力の本文は残しません。  
受理した場合は返送や再送の前に `POTR_TRACE_RESULT_OK` を 1 件記録します。

> [!NOTE]
> 未登録の相手にも `POTR_TRACE_DISCARD_SESSION` を使用します。
> 旧セッションによる破棄かどうかは、前後の受信記録にあるセッション開始時刻と ID を照合して判断します。

Table: UDP のパケット種別と採用判定を行う条件

| 種別 | 採用判定を行う条件 | 判定箇所 |
| --- | --- | --- |
| DATA、PING | 流量制御による事前の拒否を受けていない | `thread_recv_dispatch.c` の `thread_recv_dispatch_packet` |
| FIN | サービス用の受信スロットを使用している | `thread_recv_dispatch.c` の `dispatch_fin` |
| REJECT | RAW 以外で相手のセッションが既知である | `thread_recv_window.c` の `thread_recv_window_on_reject` |

既存の採用判定を通らない経路に判定を追加しません。  
認証失敗とリプレイ検査による破棄には、それぞれ `POTR_TRACE_DISCARD_AUTHENTICATION` と `POTR_TRACE_DISCARD_REPLAY` を維持します。

採用判定前に流量制御で拒否した場合の記録は別の課題として扱います。  
サービス用スロットでの既存の OK と、N 対 1 で未登録の相手を拒否したときの `POTR_TRACE_DISCARD_REFUSED` を維持します。

### 受信時の情報を振り分け先へ渡す

`potr_recv_thread.c` では、サービス用と N 対 1 のピア用の両経路で、採用判定に進む入力の OK を先に記録しないようにします。  
受信時のバイト列と長さを、解析済みパケット、受信経路番号、送信元とともに振り分け先へ渡します。  
振り分け関数には、記録関数 `potr_internal_trace_point_recv` が受け取る受信時のバイト列 (`const uint8_t *wire`) と長さ (`size_t wire_size`) を、そのままの型で引数に足します。REJECT 処理にも同じ 2 つの引数を足します。  
送信者側で処理が完了する入力を含め、採用判定を通らない経路でも既存の記録件数と順序を保ちます。

`thread_recv_dispatch.c` と `thread_recv_window.c` では、上表の判定結果が確定した箇所で `potr_internal_trace_point_recv` を呼び出します。  
`thread_recv_dispatch.h` と `thread_recv_window.h` の宣言と引数の説明を実装に合わせます。  
振り分け関数と REJECT 処理の戻り値は、引き続き経路状態の変化を表します。  
戻り値が 0 でも旧セッションと判定できないため、破棄理由の選択には使用しません。

振り分け関数の引数に合わせて、次のモックを更新します。

- `test/include/mock_porter.h` のメソッド宣言
- `test/libsrc/mock_porter/mock_porter.cc` の既定動作
- `test/libsrc/mock_porter/thread/mock_thread_recv_dispatch_packet.cc` の引数とモックへの受け渡し

記録値は `prod/include_internal/porter/trace/trace_point.h` の既存定義を使用します。  
`prod/libsrc/porter/trace/trace_point.c` では、OK の場合にだけ本文を保存対象とする処理を維持します。

## UDP の採用時に対象スロットの未完の断片を破棄する

`thread_recv_session.c` の `thread_recv_session_adopt` では、相手のセッションが既知の場合に開始時刻の秒、ナノ秒、セッション ID の順に比較します。  
最初に差がある項目の大小で新旧を判定します。

Table: 採用判定の戻り値と UDP の断片の扱い

| 相手の状態 | 受信したセッション | 判定と戻り値 | 結合中の断片 |
| --- | --- | --- | --- |
| 未知 | 初回または切断後の再接続 | 採用して 1 | 破棄 |
| 既知 | 開始時刻が後、または同時刻で ID が大きい | 更新して 1 | 破棄 |
| 既知 | 開始時刻と ID がともに一致 | 継続して 1 | 保持 |
| 既知 | 開始時刻が前、または同時刻で ID が小さい | 入力を破棄して 0 | 保持 |

FIN やヘルス チェックのタイムアウトで相手が未知に戻った場合は、切断前と同じ開始時刻と ID でも再採用時に断片を破棄します。  
断片を破棄するときは、新しいデータの結合を始める前に対象スロットの 3 項目を初期化します。

```c
*slot->frag_buf_size = 0U;
*slot->frag_count = 0U;
*slot->frag_compressed = 0;
```

確保済みのバッファーは再利用し、内容の物理的な消去は保証しません。  
`thread_recv_slot.c` と `thread_recv_slot.h` でサービス用とピア用の参照先を確認し、ほかのピアの断片を保持します。  
N 対 1 では開始時刻と ID の組でピアを検索し、未知の PING でピアを作成する手順を維持します。  
異なる組を一律に同じピアの更新として扱いません。

受信ウィンドウ、リプレイ検査用のウィンドウ、並べ替え待ち、保留中の FIN、流量制御については既存の処理を点検し、初期化の範囲を変えません。

## 採用条件と断片の扱いを正本文書と宣言に反映する

`docs/protocol.md` の「受信者のセッション採用ポリシー」に、既知の組より大きければ更新、等しければ継続、小さければ入力を破棄する手順を明記します。  
未知からの採用も含め、上表の各条件と断片の扱いを対応付けます。  
`thread_recv_session.h` の宣言コメントには、完全一致を受理する条件と、UDP で断片の 3 項目を初期化または保持する条件を戻り値とともに記載します。

`docs/functional-spec/` では、利用側から見た次の要件と照合します。  
内部の変数名やテスト手順は機能仕様に記載しません。

- `trace.md` の `POTR-TRACE-FUNC-028` で、受信記録から破棄理由を追えることを確認します。
- `session.md` の `POTR-SESSION-FUNC-002` と `POTR-SESSION-FUNC-003` で、更新時の旧状態の破棄と旧入力を退けたときの状態保持を確認します。
- `message.md` の `POTR-MESSAGE-FUNC-001` と `POTR-MESSAGE-FUNC-006` で、元のメッセージの復元と未完のメッセージの非配送を確認します。

## 追加するテストと期待結果

### 受信記録の件数と破棄理由

テストのパスは `test/src/libporter/` を起点とします。  
振り分け関数と REJECT 処理の引数を変更する箇所では、直接の呼び出しとモックの期待値も更新します。

Table: 受信から記録までの確認箇所と期待結果

| テスト ファイル | 確認内容 |
| --- | --- |
| `potrRecvThreadTest/potrRecvThreadTest.cc` | サービス用とピア用の両経路で受信情報が振り分け先へ渡り、OK の先行記録や重複がない。認証失敗、リプレイ、未登録、事前の拒否は既存の結果を保つ |
| `threadRecvDispatchTest/threadRecvDispatchTest.cc` | 旧 DATA、PING、サービス用の旧 FIN は破棄 1 件。旧 DATA の相乗り情報を受理しない。受理時の OK は返送や再送に先行する |
| `threadRecvWindowTest/threadRecvWindowRejectTest.cc` | 判定で退けた旧 REJECT は破棄 1 件。RAW と未知の場合は旧セッションと判定しない。経路状態の変化を示す戻り値を保つ |
| `tracePointTest/tracePointTest.cc` | セッションによる破棄でも開始時刻と ID を記録し、本文は空になる。正常受信では設定に従って本文を記録する |

### 採用直後の状態と利用側への配送

採用処理の単体テストでは、表に示した全条件で戻り値と 3 項目を照合します。  
初期化を確認する場合は、未完の断片がある状態から開始します。  
DATA と PING による更新、同時刻で ID が大きい場合、切断後の再採用を含めます。  
別のピアの 3 項目と未完の断片は変化しないことも確認します。

採用処理の単体テストは、`threadRecvSessionTest/` を新設して置き、`TEST_SRCS` に `thread_recv_session.c` の 1 本だけを指定します。依存実装は `ADD_SRCS` に指定します。  
`thread_recv_session.c` は現在、`threadRecvDispatchTest`、`threadRecvWindowTest`、`potrFlowControlTest` の依存実装 (`ADD_SRCS`) で、主な確認対象とするテスト ディレクトリがありません。既存のディレクトリの 2 本目の `TEST_SRCS` には追加しません。

`potrFlowControlTest/potrFlowControlTest.cc` の UDP 試験 `expiry_rollback_preserves_new_session_unnotified_limit` では、受信スロットから 3 項目を参照できるように準備します。  
`threadRecvWindowTest/threadRecvWindowRejectTest.cc` と併せて、同一セッションの継続時と更新時に流量制御の既存の動作を確認します。

配送の試験では、接続中で通知キューに余裕があり、結合後の長さが上限内となる条件を用意します。  
各例は独立に実施し、`threadRecvSlotTest/threadRecvSlotTest.cc` の結合と配送の確認に加え、セッションの採用から利用側への配送までを照合します。

Table: 未完の断片を受信した後の入力と配送結果

| 入力順 | 利用側への配送 |
| --- | --- |
| 旧通信の未完の `AB`、新通信の単発の `C` | `C` だけを 1 回 |
| 旧通信の未完の `AB`、新通信の先頭断片 `C`、最終断片 `D` | `C` の時点では 0 回、完了後に `CD` だけを 1 回 |
| 同一通信の先頭断片 `C`、最終断片 `D` | `CD` だけを 1 回 |
| 継続中の通信の先頭断片 `C`、旧入力、継続中の通信の最終断片 `D` | 旧入力の通知は 0 件、`CD` だけを 1 回 |

圧縮ありと圧縮なしの両方で、利用側が受け取る内容と回数を確認します。  
前の通信の圧縮フラグが新しいメッセージの処理に影響してはなりません。

## 作業の順序と受入条件

1. 実装前に、並行作業で変更された通信種別と役割の判定箇所を確認します。再編成と今回の受信処理の変更を分けます。
2. 受信記録と断片の初期化を修正し、宣言、モック、テスト、正本文書を実装と照合します。
3. Linux/GCC と Windows/MSVC の両環境で、変更箇所と関連テストの各ディレクトリで `make`、`make test` の順に実行します。内容のある `.warn` ファイルを確認します。
4. 通信記録を有効にし、マルチキャストの受信側で送信者 B の DATA `B1` を採用した後、送信者 A の旧 DATA `A2` を入力します。認証とリプレイ検査を通過させ、A の開始時刻が B より前の場合と、同時刻で A の ID が小さい場合を別々に確認します。
5. 保存した受信記録を開始時刻と ID で照合し、利用側の通知と突き合わせます。`B1` は OK が 1 件、`A2` は `POTR_TRACE_DISCARD_SESSION` が 1 件で、OK は 0 件、本文はなく、`A2` の通知は 0 件とします。  
   暗号化を有効にした場合、`A2` は、採用判定より前の再送攻撃の検査で破棄されます。この検査が、記録済みのセッションより古いセッションを退けるためです。破棄の理由は、上の「認証失敗とリプレイ検査による破棄」の定めのとおり `POTR_TRACE_DISCARD_REPLAY` とし、ほかの期待結果は同じです。

両環境の局所ビルドと試験が成功し、受信記録、通知、採用直後の状態、配送内容と回数がすべて期待結果に一致すれば合格です。  
再編成で行う CI と 2 台間の確認は、再編成の受入条件として維持します。
