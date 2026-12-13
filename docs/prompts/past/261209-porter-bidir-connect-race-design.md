<!--
生成元: agree-before-implement スキル
文書種別: 最終仕様 (design)
最終更新日時: 2026-12-09 06:43:00 JST
最終更新エージェント: claude code (Opus 5.5) / セッション ID: session_01KJc53QX58Mr98Ysb42caFt
稼働 OS: Linux (WSL)
上流文書: `261209-porter-bidir-connect-race-overview.md` (全体管理文書)、`261209-porter-bidir-connect-race-discussion.md` (検討用 Markdown)、`261209-porter-bidir-connect-race-lightadr.md` (簡易 ADR)。いずれも削除されている場合があります。
再開手順: このファイルを開いたエージェントは、作業の前に agree-before-implement スキルを読み込んでください。上流文書の全体管理文書が存在する場合は、その再開手順に従って進行位置を確認し、決定事項を簡易 ADR で、判断の経緯を検討用 Markdown の Q&A で確認します。存在しない場合は、この文書を単体の最終仕様として扱います。最終更新エージェントのセッション情報や稼働 OS・最終更新日時が参照可能であれば再開時のコンテキストや環境差分の把握に利用し、別エージェントや別環境・別 OS からの引き継ぎ、担当変更によりセッションが見つからない場合も異常とせず、文書の記載から継続してください。
-->

# 261209 双方向の接続確立の競合 最終仕様

## 目的と範囲

### 目的

双方向 UDP の通信種別で、先に CONNECTED になった側が送った最初の DATA を、相手側が未接続として破棄しないようにします。CONNECTED の通知を受けた直後に送る利用者のすべてで、最初の DATA が失われないことを porter が保証します。

### 対象

| 対象 | 内容 |
|---|---|
| 通信種別 | type 7 `POTR_TYPE_UNICAST_BIDIR`、type 8 `POTR_TYPE_UNICAST_BIDIR_N1` |
| ライブラリ | `app/porter/prod/libsrc/porter/thread/` の受信の処理 |
| 単体テスト | `app/porter/test/src/libporter/threadRecvWindowTest/` |
| 計測コマンド | `app/porter/prod/src/cmd/porter-bench/porter-bench.cc` の p7 の失敗時の診断の表示 |
| 正本ドキュメント | `app/porter/docs/health-check.md`、`app/porter/docs/sequence-bidir.md`、`app/porter/docs/functional-spec/health.md` |

### 対象外

- TCP (type 9、10): 送信側が DATA の前に最新の経路状態の PING を同じストリームへ書き込み、相手は DATA より先に PING を処理して CONNECTED になるため、この競合は起きません。
- 片方向 (type 1〜6): 受信側は最初の有効な DATA で CONNECTED になるため、この競合は起きません。
- 電文の形式: 変更しません。
- p7 の振る舞い: 送信前の待機は加えません。p7 は、CONNECTED の直後に送る利用者の典型として、この対策の確認に使います。

## 原因

双方向 UDP は、経路ごとに次の 2 つの条件がそろった時点で CONNECTED になります。

- 自分が相手の PING を受信している (`path_ping_state` が NORMAL)。
- 相手が、自分の PING を受信していると通知している (`remote_path_ping_state` が NORMAL)。

2 つの条件は往復の PING で順に満たされるため、両端が CONNECTED になる時刻はずれます。先に CONNECTED になった側がすぐに DATA を送ると、相手側はまだ未接続のため、`thread_recv_slot_deliver_payload_elem` で DATA を破棄します。通番は進むため、DATA は再送されません。

```mermaid
sequenceDiagram
    participant C as クライアント
    participant S as サーバー
    C->>S: PING (クライアントの受信状態: 未定)
    Note over S: path=NORMAL、remote=未定 → 未接続
    S->>C: PING (サーバーの受信状態: NORMAL)
    Note over C: path=NORMAL、remote=NORMAL → CONNECTED
    C->>S: DATA
    Note over S: 未接続のため破棄 (変更前)
    C->>S: PING (クライアントの受信状態: NORMAL)
    Note over S: ここで CONNECTED (変更前)
```

Figure: 変更前の接続確立の競合

## ライブラリの変更

### 判定の根拠

相手が DATA を送れるのは、相手が CONNECTED のときだけです。未接続の間、`potr_service_send` は `POTR_ERR_DISCONNECTED` を返します。相手が CONNECTED であることは、相手が自分の PING を受信していることを含みます。したがって、自分が相手の PING を受信している経路に相手の有効な DATA が届いた場合、その経路では往復の疎通が成り立っています。

### 判定の条件

双方向 UDP の受信側は、相手から DATA を受信ウィンドウへ受け付けた後、配送の前に、DATA が届いた経路 `k` について次の条件をすべて満たすかを判定します。

| 条件 | 内容 |
|---|---|
| 通信種別 | type 7、または type 8 のピア (`slot->peer != NULL`) |
| 自分の受信状態 | `path_ping_state[k]` が `POTR_PING_STATE_NORMAL` |
| 相手が通知した受信状態 | `remote_path_ping_state[k]` が `POTR_PING_STATE_UNDEFINED` (相手から未通知) |

条件を満たす場合は、`remote_path_ping_state[k]` を `POTR_PING_STATE_NORMAL` にし、`thread_recv_sync_path_state` で経路とサービス (type 8 はピア) の状態を同期します。同期によって CONNECTED と経路の CONNECTED が通知され、その後で DATA が配送されます。

相手が受信できていないと通知している経路 (`remote_path_ping_state[k]` が `POTR_PING_STATE_ABNORMAL`) では判定しません。片方向だけ到達している経路を接続とみなさないためです。`remote_path_ping_state[k]` がすでに NORMAL の場合は、状態が変わらないため同期しません。

> [!NOTE]
> FIN、REJECT、通知キューの容量超過、PING のタイムアウトで切断した場合、porter は自分の経路の受信状態を `POTR_PING_STATE_UNDEFINED` に戻します (type 8 のタイムアウトと FIN ではピアを解放します)。そのため、切断の後に届いた DATA は判定の条件を満たさず、従来どおり、相手の PING を受信して自分の受信状態が NORMAL に戻るまで破棄されます。通知キューの容量超過で切断した相手の DATA は、`potr_internal_flow_control_refused` により受信ウィンドウへの受け付けの前に除外されます。

### 実装の箇所

- `thread/thread_recv_window.c` の `thread_recv_window_accept_outer`: 片方向の通信種別で DATA が経路の生存を更新する既存の処理の隣に、双方向 UDP の判定を加えます。配送 (`slot_drain_recv_window`) より前に行います。
- 判定の関数は `thread/thread_recv_session.c` に `static` でない内部関数として置き、`thread_recv_session.h` で宣言します。関数名は、判定の内容を略さずに表す名前とします (例: `thread_recv_infer_remote_path_state_from_data`)。Doxygen コメントは宣言に記載します。
- 判定の結果、状態が変わった場合は、トレース (`CPLAT_TRACE_LEVEL_VERBOSE`) に、サービス ID、ピア ID、経路番号を出力します。

### 変更後の接続確立

```mermaid
sequenceDiagram
    participant C as クライアント
    participant S as サーバー
    C->>S: PING (クライアントの受信状態: 未定)
    Note over S: path=NORMAL、remote=未定 → 未接続
    S->>C: PING (サーバーの受信状態: NORMAL)
    Note over C: path=NORMAL、remote=NORMAL → CONNECTED
    C->>S: DATA
    Note over S: path=NORMAL、remote=未定<br/>→ remote を NORMAL とみなす → CONNECTED を通知 → DATA を配送
    C->>S: PING (クライアントの受信状態: NORMAL)
    Note over S: 状態は変わらない
```

Figure: 変更後の接続確立

### 変更前の版との互換

電文の形式と送信側の振る舞いは変わりません。変更後の版が受信側の場合に、変更前の版の送信側が CONNECTED の直後に送った DATA も破棄されなくなります。変更前の版が受信側の場合は、従来どおりの振る舞いです。

## porter-bench の p7 の診断の表示

p7 の失敗時 (`stage=register_incomplete` または `stage=connect_incomplete`) の表示から `server_peer_connected` を外し、サーバーの接続済みピア数を全体の値として 1 行表示します。`peer_id` は登録の応答で初めて分かるため、登録の前はクライアントとサーバーのピアを対応付けられないからです。未完了の判定 (`pending` の数え方) と、p7 の振る舞いは変えません。

```text
[P7] stage=register_incomplete pending=1/4
[P7]   server_connected_peers=4 clients=4
[P7]   client=2 connected=1 registered=0
```

## 正本ドキュメントの更新

| 文書 | 更新の内容 |
|---|---|
| `docs/health-check.md` | 「回線確立 (CONNECTED) 検出」の双方向 UDP の発火条件と手順に、相手の有効な DATA による判定を加える。「接続状態別の実装」の type 7 と type 8 の「CONNECTED 前」の行に、判定の条件を加える |
| `docs/sequence-bidir.md` | 1:1 と N:1 の接続のシーケンスを、PING の往復と、DATA による判定に合わせる (N:1 の図は、未知のピアの DATA で接続する古い記載になっているため、PING でピアを生成する現在の振る舞いに直す) |
| `docs/functional-spec/health.md` | 機能要件に `POTR-HEALTH-FUNC-012` (UUID `1a0cb954-9f38-4c7c-ab7d-ce7e0a275c78`) を加え、「双方向の到達性の判定」の節に説明を加える |

`POTR-HEALTH-FUNC-012` の文言は次のとおりです。

> porter の死活監視機能は、双方向の通信種別において、相手の疎通を確認するためのメッセージを受信している経路で相手の利用側メッセージを受理した場合、相手が受信できていないことを通知していなければ、その経路を相手が受信できている経路とみなし、通信の確立を通知してから利用側メッセージを届けます。

## テスト

### 単体テスト

`test/src/libporter/threadRecvWindowTest/` に、`thread_recv_window_accept_outer` を対象に次のテストを加えます。テストの構成とエビデンスは testfw の規則 (create-unit-test スキル) に従います。

| 観点 | 前提 | 期待 |
|---|---|---|
| type 7 の判定 | `path_ping_state[k]` が NORMAL、`remote_path_ping_state[k]` が UNDEFINED、未接続 | `remote_path_ping_state[k]` が NORMAL になり、CONNECTED と経路の CONNECTED が DATA より先に通知され、DATA が配送される |
| type 8 の判定 | ピアについて同じ前提 | ピアの CONNECTED が DATA より先に通知され、DATA が配送される |
| 相手が受信できていないと通知 | `remote_path_ping_state[k]` が ABNORMAL | 状態は変わらず、DATA は破棄される |
| 自分が受信していない | `path_ping_state[k]` が NORMAL でない | 状態は変わらず、DATA は破棄される |
| すでに接続済み | `remote_path_ping_state[k]` が NORMAL、接続済み | 接続の通知は重ならず、DATA が配送される |
| 片方向の通信種別 | type 4 など | 既存の振る舞い (DATA で経路の生存を更新) が変わらない |

### 結合の確認

p7 を、Linux (WSL) と Windows (Windows 側のセッションへの依頼) で 250 回ずつ反復します。反復の間、同じ環境でほかのビルドとテストを実行しません。

## 受入条件

| ID | 条件 | 確認の方法 |
|---|---|---|
| AC-01 | 双方向 UDP の受信側が、判定の条件を満たす DATA を受け付けたとき、CONNECTED を通知してから DATA を配送する | 単体テスト (Linux と Windows) |
| AC-02 | 相手が受信できていないと通知している経路、または自分が相手の PING を受信していない経路の DATA では、判定しない | 単体テスト |
| AC-03 | 片方向と TCP の通信種別の振る舞いが変わらない | porter の既存の単体テストの合格 |
| AC-04 | p7 を Linux と Windows で 250 回ずつ反復し、失敗が 0 件 | 反復の結果の記録 |
| AC-05 | p7 の失敗時の表示に `server_peer_connected` がなく、サーバーの接続済みピア数が表示される | ソースの確認と、失敗時の表示の確認 (一時的に期限を短くした起動、または単体の確認) |
| AC-06 | 正本ドキュメント 3 本が変更後の振る舞いを示し、機能仕様の検査 (`app/general/bin/check_functional_spec.py`) が合格する | 文書の確認と検査の実行 |
| AC-07 | porter の変更したディレクトリの make と make test が両 OS で合格し、内容のある `.warn` がない。clang-format、`check_c_topdown.py`、`check_c_blank_lines.py`、`text_style_jp.py`、テストのコメントの検査に指摘がない | ローカルの確認、Windows 側のセッション、CI |
| AC-08 | CI の全ジョブが成功し、警告のまとめと注釈がない | CI |

## 作業の順序

1. ライブラリの変更 (`thread_recv_session.c`、`thread_recv_session.h`、`thread_recv_window.c`)
2. 単体テストの追加 (`threadRecvWindowTest`)
3. porter-bench の p7 の診断の表示
4. 正本ドキュメント 3 本の更新
5. Linux の局所テストと機械的な検査
6. Windows 側のセッションへの確認の依頼と CI
7. p7 の反復 (Linux と Windows で 250 回ずつ)
8. 受入条件の確認、簡易 ADR の最終確認、残課題一覧の整理、対策元 BL-004 の最終状態の記録

## 知見の反映計画

| 知見 | 反映先 |
|---|---|
| 双方向 UDP では、相手の有効な DATA が往復の疎通の証拠になり、受信側はそれで接続を確立する | `docs/health-check.md`、`docs/functional-spec/health.md` (`POTR-HEALTH-FUNC-012`) |
| 判定の条件と、相手が受信できていないと通知している経路を除く理由 | 判定の関数の Doxygen コメント (宣言側) |
| 接続確立のシーケンス | `docs/sequence-bidir.md` |
