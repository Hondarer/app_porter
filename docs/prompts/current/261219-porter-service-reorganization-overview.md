<!--
生成元: agree-before-implement スキル
文書種別: 全体管理文書 (overview)
最終更新日時: 2026-12-19 11:00:58 JST
最終更新エージェント: claude code / セッション ID: session_01KJc53T1R1GDcwNHSVt5a4a
稼働 OS: Linux (WSL)
上流文書: `261218-porter-service-reorganization-advisory.md`、`261218-porter-service-reorganization-backlog.md`
下流文書: `261219-porter-service-reorganization-discussion.md`、`261219-porter-service-reorganization-lightadr.md`、`261219-porter-service-reorganization-design.md`、`261219-porter-service-reorganization-backlog.md` (未作成・削除あり)
再開手順: 作業前に agree-before-implement スキル (`SKILL.md`) を読み込んでください (正規のスキル配置先に見つからない場合は、ワークスペースや環境内のパスから探索してください)。この文書と最新の検討用 Markdown、対象成果物の実態を照合し、作業 WBS の `← **CURRENT**` (並行待機時は `🔁️`) から再開します。
-->

# 261219 porter サービス再編成 全体管理

## 案件の識別

検討 ID: 261219-porter-service-reorganization

検討用 Markdown の版: 1

状態: 検討中

## 作業 WBS と進捗管理

凡例: ⏸️ 未着手、🔁️ 実施中、🚫 ブロック中、⚠️ 要注意、✅ 完了。現在取り組んでいる末端項目の末尾に `← **CURRENT**` を付けます。

- 🔁️ 1. 検討用 Markdown のための情報収集と質問の実施
    - ✅ 1.1. 前提条件と要求事項の調査 (事前検討の `261218-porter-service-reorganization-advisory.md` と `-backlog.md` を、Fable のサブエージェントがソースと照合して詳細化。porter 25ca0f8)
    - ✅ 1.2. 課題・論点の抽出と確認項目 (版 1 の [Q-001](261219-porter-service-reorganization-discussion.md#q-001-リポジトリの外の利用者の有無) から [Q-039](261219-porter-service-reorganization-discussion.md#q-039-受け入れ条件の出どころ)) の作成 (Fable のサブエージェントに委譲)
    - 🔁️ 1.3. ユーザー回答の受付と記録 (版 1。Q-001 から Q-039) ← **CURRENT**
    - ⏸️ 1.4. 回答検証、簡易 ADR (`lightadr.md`) 反映、WBS 見直し
- ⏸️ 2. 前提合意と残懸念の解消 (第 1 ゲート: 自動通過)
    - ⏸️ 2.1. 全論点の未解決事項・質問の解消確認
    - ⏸️ 2.2. 方針確定・簡易 ADR 一致確認・合意版記録
- ⏸️ 3. 最終仕様 (`design.md`) の作成と承認の受付 (第 2 ゲート)
    - ⏸️ 3.1. 最終仕様 (`261219-porter-service-reorganization-design.md`) の作成
    - ⏸️ 3.2. 受入条件と整合性の確認
    - ⏸️ 3.3. 最終仕様の承認の受付 (第 2 ゲート)
- ⏸️ 4. 承認された最終仕様に従った作業の実施 (フェーズ分けと範囲は Q&A で決め、決定後に小項目を展開します)
    - ⏸️ 4.1. 対象成果物の作成・更新 (範囲は未確定)
    - ⏸️ 4.2. 正本ドキュメント・コード コメントへの永続的知見の反映
    - ⏸️ 4.3. 局所テストおよび機械的検証の実施
    - ⏸️ 4.4. 受入条件への適合確認
    - ⏸️ 4.5. 簡易 ADR (`lightadr.md`) の最終確認
    - ⏸️ 4.6. 残課題一覧 (`backlog.md`) の再構築と整理、対策元の `261218-porter-service-reorganization-backlog.md` の最終状態の記録
- ⏸️ 5. 成果物の承認の受付 (第 3 ゲート)
    - ⏸️ 5.1. 成果物・検証結果・残課題の提示
    - ⏸️ 5.2. 成果物の承認の受付 (第 3 ゲート・終了処理)

## 対象と参照資料

対象成果物: porter のサービス定義、公開 API、送受信と接続の実装、設定、テスト、正本の文書 (範囲は Q&A で確定)

今回の対象範囲: 未確認 (対策元の残課題 BL-001 から BL-010 のうち、どこまでをこの案件で扱うかを Q&A で確定)

書き込み可能な検討文書: この文書、検討用 Markdown (`261219-porter-service-reorganization-discussion.md`)、簡易 ADR (`261219-porter-service-reorganization-lightadr.md`)、残課題一覧 (`261219-porter-service-reorganization-backlog.md`、必要時)、対策元の `261218-porter-service-reorganization-backlog.md` (継続状況の欄)

参照資料と版:

- ユーザーの指示 (2026-12-19、対話)。「[porter サービス再編成] はコミットしたうえで、discussion を開始したい。/agree-before-implement をリロードして、案件開始してください。」
- `261218-porter-service-reorganization-advisory.md` と `261218-porter-service-reorganization-backlog.md` (ソースとの照合済みの版。porter dee6e5f、ルート 5475d05b)。
- app/porter のソース (照合の基準はコミット 25ca0f8)。

## 観点別の確認

| 観点 | 状態 | 根拠・関連 Q |
| --- | --- | --- |
| 目的・利用者 | 未解決 | [Q-001](261219-porter-service-reorganization-discussion.md#q-001-リポジトリの外の利用者の有無)、[Q-008](261219-porter-service-reorganization-discussion.md#q-008-資源の削減効果の合否基準)、[Q-019](261219-porter-service-reorganization-discussion.md#q-019-udp-ユニキャスト-group-の動的な加入) |
| 範囲・境界 | 未解決 | [Q-002](261219-porter-service-reorganization-discussion.md#q-002-この案件で実装まで進める範囲)、[Q-003](261219-porter-service-reorganization-discussion.md#q-003-後続の案件の分け方)、[Q-004](261219-porter-service-reorganization-discussion.md#q-004-フェーズの区切りの採否)、[Q-007](261219-porter-service-reorganization-discussion.md#q-007-未実装の通信種別の公開時期)、[Q-035](261219-porter-service-reorganization-discussion.md#q-035-旧種別の実装を削除する時期)、[Q-036](261219-porter-service-reorganization-discussion.md#q-036-旧双方向のシーケンス文書の扱い) |
| 入力・根拠 | 未解決 | [Q-033](261219-porter-service-reorganization-discussion.md#q-033-設計の前に確かめる未確認点)、[Q-034](261219-porter-service-reorganization-discussion.md#q-034-os-の動作を確かめる手段) |
| 整合性・依存関係 | 未解決 | [Q-005](261219-porter-service-reorganization-discussion.md#q-005-判定関数への置き換えの先行)、[Q-006](261219-porter-service-reorganization-discussion.md#q-006-udp-と-tcp-の実装順)、[Q-009](261219-porter-service-reorganization-discussion.md#q-009-役割の列挙子の名前)、[Q-010](261219-porter-service-reorganization-discussion.md#q-010-通信種別の列挙値の番号)、[Q-011](261219-porter-service-reorganization-discussion.md#q-011-旧設定名を読み込んだ場合の扱い)、[Q-012](261219-porter-service-reorganization-discussion.md#q-012-group-のポートの設定キー)、[Q-013](261219-porter-service-reorganization-discussion.md#q-013-メンバー定義の書式)、[Q-014](261219-porter-service-reorganization-discussion.md#q-014-自局のメンバー-id-を渡す-api-の形)、[Q-015](261219-porter-service-reorganization-discussion.md#q-015-メンバー-id-と-peer_id-の関係)、[Q-016](261219-porter-service-reorganization-discussion.md#q-016-送信者の識別方法とパケット形式)、[Q-021](261219-porter-service-reorganization-discussion.md#q-021-片方向の種別に渡した-peer_id-の扱い)、[Q-022](261219-porter-service-reorganization-discussion.md#q-022-共通宛先の-group-で個別送信を拒否する戻り値)、[Q-029](261219-porter-service-reorganization-discussion.md#q-029-片方向-tcp-の構造の載せ替え)、[Q-030](261219-porter-service-reorganization-discussion.md#q-030-認証と暗号化の方針を決める時期) |
| 実現性・例外 | 未解決 | [Q-017](261219-porter-service-reorganization-discussion.md#q-017-自局から戻ったデータの除外方法)、[Q-018](261219-porter-service-reorganization-discussion.md#q-018-同一ホストの複数参加者の対応範囲)、[Q-020](261219-porter-service-reorganization-discussion.md#q-020-マルチキャストとブロードキャストの-group-の参加者の列挙)、[Q-023](261219-porter-service-reorganization-discussion.md#q-023-非ブロッキングの全員送信で空きが足りない場合)、[Q-024](261219-porter-service-reorganization-discussion.md#q-024-ブロッキングの全員送信の部分的な失敗の戻り値)、[Q-025](261219-porter-service-reorganization-discussion.md#q-025-片方向-raw-ユニキャストの送信役への通知)、[Q-026](261219-porter-service-reorganization-discussion.md#q-026-group-での個別切断の-api)、[Q-027](261219-porter-service-reorganization-discussion.md#q-027-ブロードキャスト-group-のソケット構成)、[Q-028](261219-porter-service-reorganization-discussion.md#q-028-tcp-group-の受け付けの並行化)、[Q-031](261219-porter-service-reorganization-discussion.md#q-031-同じ鍵でのノンスの重複の避け方)、[Q-032](261219-porter-service-reorganization-discussion.md#q-032-証明書方式の-group-への対応時期) |
| 受入条件・検証 | 未解決 | [Q-037](261219-porter-service-reorganization-discussion.md#q-037-検証を行う環境と全体テストの時期)、[Q-038](261219-porter-service-reorganization-discussion.md#q-038-複数ホストの結合テストの範囲)、[Q-039](261219-porter-service-reorganization-discussion.md#q-039-受け入れ条件の出どころ)、[Q-008](261219-porter-service-reorganization-discussion.md#q-008-資源の削減効果の合否基準) |

## 質問一覧

| Q-ID | 論点 | 状態 | 依存・関連 | 反映先の決定 |
| --- | --- | --- | --- | --- |
| [Q-001](261219-porter-service-reorganization-discussion.md#q-001-リポジトリの外の利用者の有無) | リポジトリの外の利用者の有無 | 未回答 | なし | 未反映 |
| [Q-002](261219-porter-service-reorganization-discussion.md#q-002-この案件で実装まで進める範囲) | この案件で実装まで進める範囲 | 未回答 | Q-003、Q-004、Q-007 | 未反映 |
| [Q-003](261219-porter-service-reorganization-discussion.md#q-003-後続の案件の分け方) | 後続の案件の分け方 | 未回答 | Q-002、Q-004 | 未反映 |
| [Q-004](261219-porter-service-reorganization-discussion.md#q-004-フェーズの区切りの採否) | フェーズの区切りの採否 | 未回答 | Q-002、Q-005、Q-006 | 未反映 |
| [Q-005](261219-porter-service-reorganization-discussion.md#q-005-判定関数への置き換えの先行) | 判定関数への置き換えの先行 | 未回答 | Q-004、Q-037 | 未反映 |
| [Q-006](261219-porter-service-reorganization-discussion.md#q-006-udp-と-tcp-の実装順) | UDP と TCP の実装順 | 未回答 | Q-002、Q-004 | 未反映 |
| [Q-007](261219-porter-service-reorganization-discussion.md#q-007-未実装の通信種別の公開時期) | 未実装の通信種別の公開時期 | 未回答 | Q-002、Q-010 | 未反映 |
| [Q-008](261219-porter-service-reorganization-discussion.md#q-008-資源の削減効果の合否基準) | 資源の削減効果の合否基準 | 未回答 | Q-028、Q-039 | 未反映 |
| [Q-009](261219-porter-service-reorganization-discussion.md#q-009-役割の列挙子の名前) | 役割の列挙子の名前 | 未回答 | Q-013 | 未反映 |
| [Q-010](261219-porter-service-reorganization-discussion.md#q-010-通信種別の列挙値の番号) | 通信種別の列挙値の番号 | 未回答 | Q-001、Q-007、Q-011 | 未反映 |
| [Q-011](261219-porter-service-reorganization-discussion.md#q-011-旧設定名を読み込んだ場合の扱い) | 旧設定名を読み込んだ場合の扱い | 未回答 | Q-001、Q-010、Q-035 | 未反映 |
| [Q-012](261219-porter-service-reorganization-discussion.md#q-012-group-のポートの設定キー) | GROUP のポートの設定キー | 未回答 | Q-013 | 未反映 |
| [Q-013](261219-porter-service-reorganization-discussion.md#q-013-メンバー定義の書式) | メンバー定義の書式 | 未回答 | Q-012、Q-015、Q-020 | 未反映 |
| [Q-014](261219-porter-service-reorganization-discussion.md#q-014-自局のメンバー-id-を渡す-api-の形) | 自局のメンバー ID を渡す API の形 | 未回答 | Q-001、Q-015 | 未反映 |
| [Q-015](261219-porter-service-reorganization-discussion.md#q-015-メンバー-id-と-peer_id-の関係) | メンバー ID と peer_id の関係 | 未回答 | Q-014、Q-016、Q-020 | 未反映 |
| [Q-016](261219-porter-service-reorganization-discussion.md#q-016-送信者の識別方法とパケット形式) | 送信者の識別方法とパケット形式 | 未回答 | Q-001、Q-015、Q-017、Q-018、Q-020、Q-031 | 未反映 |
| [Q-017](261219-porter-service-reorganization-discussion.md#q-017-自局から戻ったデータの除外方法) | 自局から戻ったデータの除外方法 | 未回答 | Q-016、Q-018、Q-033 | 未反映 |
| [Q-018](261219-porter-service-reorganization-discussion.md#q-018-同一ホストの複数参加者の対応範囲) | 同一ホストの複数参加者の対応範囲 | 未回答 | Q-016、Q-027、Q-033、Q-038 | 未反映 |
| [Q-019](261219-porter-service-reorganization-discussion.md#q-019-udp-ユニキャスト-group-の動的な加入) | UDP ユニキャスト GROUP の動的な加入 | 未回答 | Q-013、Q-020、Q-035 | 未反映 |
| [Q-020](261219-porter-service-reorganization-discussion.md#q-020-マルチキャストとブロードキャストの-group-の参加者の列挙) | マルチキャストとブロードキャストの GROUP の参加者の列挙 | 未回答 | Q-013、Q-015、Q-016、Q-019 | 未反映 |
| [Q-021](261219-porter-service-reorganization-discussion.md#q-021-片方向の種別に渡した-peer_id-の扱い) | 片方向の種別に渡した peer_id の扱い | 未回答 | Q-022 | 未反映 |
| [Q-022](261219-porter-service-reorganization-discussion.md#q-022-共通宛先の-group-で個別送信を拒否する戻り値) | 共通宛先の GROUP で個別送信を拒否する戻り値 | 未回答 | Q-021 | 未反映 |
| [Q-023](261219-porter-service-reorganization-discussion.md#q-023-非ブロッキングの全員送信で空きが足りない場合) | 非ブロッキングの全員送信で空きが足りない場合 | 未回答 | Q-024 | 未反映 |
| [Q-024](261219-porter-service-reorganization-discussion.md#q-024-ブロッキングの全員送信の部分的な失敗の戻り値) | ブロッキングの全員送信の部分的な失敗の戻り値 | 未回答 | Q-023 | 未反映 |
| [Q-025](261219-porter-service-reorganization-discussion.md#q-025-片方向-raw-ユニキャストの送信役への通知) | 片方向 RAW ユニキャストの送信役への通知 | 未回答 | Q-021 | 未反映 |
| [Q-026](261219-porter-service-reorganization-discussion.md#q-026-group-での個別切断の-api) | GROUP での個別切断の API | 未回答 | Q-019、Q-035 | 未反映 |
| [Q-027](261219-porter-service-reorganization-discussion.md#q-027-ブロードキャスト-group-のソケット構成) | ブロードキャスト GROUP のソケット構成 | 未回答 | Q-018、Q-033 | 未反映 |
| [Q-028](261219-porter-service-reorganization-discussion.md#q-028-tcp-group-の受け付けの並行化) | TCP GROUP の受け付けの並行化 | 未回答 | Q-006、Q-008、Q-029 | 未反映 |
| [Q-029](261219-porter-service-reorganization-discussion.md#q-029-片方向-tcp-の構造の載せ替え) | 片方向 TCP の構造の載せ替え | 未回答 | Q-006、Q-028 | 未反映 |
| [Q-030](261219-porter-service-reorganization-discussion.md#q-030-認証と暗号化の方針を決める時期) | 認証と暗号化の方針を決める時期 | 未回答 | Q-016、Q-031、Q-032、Q-033 | 未反映 |
| [Q-031](261219-porter-service-reorganization-discussion.md#q-031-同じ鍵でのノンスの重複の避け方) | 同じ鍵でのノンスの重複の避け方 | 未回答 | Q-016、Q-030 | 未反映 |
| [Q-032](261219-porter-service-reorganization-discussion.md#q-032-証明書方式の-group-への対応時期) | 証明書方式の GROUP への対応時期 | 未回答 | Q-030、Q-033 | 未反映 |
| [Q-033](261219-porter-service-reorganization-discussion.md#q-033-設計の前に確かめる未確認点) | 設計の前に確かめる未確認点 | 未回答 | Q-001、Q-002、Q-034 | 未反映 |
| [Q-034](261219-porter-service-reorganization-discussion.md#q-034-os-の動作を確かめる手段) | OS の動作を確かめる手段 | 未回答 | Q-033、Q-037 | 未反映 |
| [Q-035](261219-porter-service-reorganization-discussion.md#q-035-旧種別の実装を削除する時期) | 旧種別の実装を削除する時期 | 未回答 | Q-002、Q-011、Q-019、Q-026、Q-036 | 未反映 |
| [Q-036](261219-porter-service-reorganization-discussion.md#q-036-旧双方向のシーケンス文書の扱い) | 旧双方向のシーケンス文書の扱い | 未回答 | Q-035 | 未反映 |
| [Q-037](261219-porter-service-reorganization-discussion.md#q-037-検証を行う環境と全体テストの時期) | 検証を行う環境と全体テストの時期 | 未回答 | Q-005、Q-034、Q-038 | 未反映 |
| [Q-038](261219-porter-service-reorganization-discussion.md#q-038-複数ホストの結合テストの範囲) | 複数ホストの結合テストの範囲 | 未回答 | Q-018、Q-037、Q-039 | 未反映 |
| [Q-039](261219-porter-service-reorganization-discussion.md#q-039-受け入れ条件の出どころ) | 受け入れ条件の出どころ | 未回答 | Q-002、Q-008、Q-038 | 未反映 |

## 対象成果物と合意版

最終仕様の設計書: `261219-porter-service-reorganization-design.md`

検討用 Markdown の合意版 (第 1 ゲート): 未確定

最終仕様の合意版 (第 2 ゲート): 未承認

更新予定の成果物: 未確定

受入条件: 未確定

## 経緯

| 日時 (JST) | 出来事 | 内容・参照先 |
| --- | --- | --- |
| 2026-12-19 10:50 | 案件の開始 | ユーザーの指示で、対策元の残課題一覧 `261218-porter-service-reorganization-backlog.md` の継続案件として開始しました。事前検討の 2 文書をコミットしました (ルート 5475d05b)。全体管理文書を作成し、確認項目の作成を Fable のサブエージェントに委譲しました |
| 2026-12-19 11:00 | 検討用 Markdown の版 1 の作成 | Fable のサブエージェントが、事前検討の 2 文書とソースから、質問 [Q-001](261219-porter-service-reorganization-discussion.md#q-001-リポジトリの外の利用者の有無) から [Q-039](261219-porter-service-reorganization-discussion.md#q-039-受け入れ条件の出どころ) を作りました。Q の間のリンク 155 か所がすべて見出しに対応することを確かめました。回答を依頼しました |

## 反映と検証の記録

未着手。作業後の対応箇所、検証結果、未完了項目を記録します。
