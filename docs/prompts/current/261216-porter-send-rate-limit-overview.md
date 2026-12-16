<!--
生成元: agree-before-implement スキル
文書種別: 全体管理文書 (overview)
最終更新日時: 2026-12-16 12:12:30 JST
最終更新エージェント: claude code / セッション ID: session_01KJc53T1R1GDcwNHSVt5a4a
稼働 OS: Linux (WSL)
上流文書: 261214-porter-send-rate-limit-backlog.md (BL-001)、261214-porter-send-rate-limit-advisory.md
下流文書: 261216-porter-send-rate-limit-discussion.md、261216-porter-send-rate-limit-lightadr.md、261216-porter-send-rate-limit-design.md、261216-porter-send-rate-limit-backlog.md (未作成・削除あり)
再開手順: 作業前に agree-before-implement スキル (SKILL.md) を読み込んでください (正規のスキル配置先に見つからない場合は、ワークスペースや環境内のパスから探索してください)。この文書と最新の検討用 Markdown、対象成果物の実態を照合し、作業 WBS の ← **CURRENT** (並行待機時は 🔁️) から再開します。
-->

# 261216 porter の送信帯域制限 全体管理

## 案件の識別

検討 ID: 261216-porter-send-rate-limit

検討用 Markdown の版: 1

状態: 検討中

## 作業 WBS と進捗管理

凡例: ⏸️ 未着手、🔁️ 実施中、🚫 ブロック中、⚠️ 要注意、✅ 完了。現在取り組んでいる末端項目の末尾に `← **CURRENT**` を付けます。

- 🔁️ 0. 対策元の残課題一覧の更新
    - ✅ 0.1. 対策元 ([BL-001](261214-porter-send-rate-limit-backlog.md#bl-001-一定時間内の送信量を制限する方法を決める)) の状態を「検討中」にし、継続案件を記録
    - ⏸️ 0.2. 最終仕様の作成時に、確定方針と状態「対応中」を記録
    - ⏸️ 0.3. 実装と検証の完了時に、状態「対応済み」と対処内容を記録
- 🔁️ 1. 検討用 Markdown のための情報収集と質問の実施
    - ✅ 1.1. 前提条件と要求事項の調査 (アドバイザリの記載を porter 2fb2818 の送信経路と照合)
    - ✅ 1.2. 課題・論点の抽出と確認項目 ([Q-001](261216-porter-send-rate-limit-discussion.md#q-001-送信量の制限を-porter-に組み込むか) から [Q-010](261216-porter-send-rate-limit-discussion.md#q-010-着手の時期)) の作成
    - 🔁️ 1.3. ユーザー回答の受付と記録 (版 1) ← **CURRENT**
    - ⏸️ 1.4. 回答検証、簡易 ADR (lightadr.md) 反映、WBS 見直し
- ⏸️ 2. 前提合意と残懸念の解消 (第 1 ゲート: 自動通過)
    - ⏸️ 2.1. 全論点の未解決事項・質問の解消確認
    - ⏸️ 2.2. 方針確定・簡易 ADR 一致確認・合意版記録
- ⏸️ 3. 最終仕様 (design.md) の作成と承認の受付 (第 2 ゲート)
    - ⏸️ 3.1. 最終仕様 (261216-porter-send-rate-limit-design.md) の作成
    - ⏸️ 3.2. 受入条件と整合性の確認
    - ⏸️ 3.3. 最終仕様の承認の受付 (第 2 ゲート)
- ⏸️ 4. 承認された最終仕様に従った作業の実施 (項目は最終仕様の作成時に具体化)
    - ⏸️ 4.1. 機能仕様 (通信方式、配送) の適用範囲と要件の改訂
    - ⏸️ 4.2. 設定の追加と検査 (設定仕様と設定の読み込み)
    - ⏸️ 4.3. 送信量の計上と待機の実装 (送信スレッド、ソケット入出力、制御パケットの送信経路)
    - ⏸️ 4.4. 単体テストと結合テストの追加
    - ⏸️ 4.5. 正本ドキュメント・コード コメントへの永続的知見の反映
    - ⏸️ 4.6. 局所テストおよび機械的検証の実施 (Windows での確認を含む)
    - ⏸️ 4.7. 受入条件への適合確認
    - ⏸️ 4.8. 簡易 ADR (lightadr.md) の最終確認
    - ⏸️ 4.9. 残課題一覧 (backlog.md) の再構築と整理
- ⏸️ 5. 成果物の承認の受付 (第 3 ゲート)
    - ⏸️ 5.1. 成果物・検証結果・残課題の提示
    - ⏸️ 5.2. 成果物の承認の受付 (第 3 ゲート・終了処理)

## 対象と参照資料

対象成果物: 未確定 ([Q-001](261216-porter-send-rate-limit-discussion.md#q-001-送信量の制限を-porter-に組み込むか) の回答で決まる。組み込む場合は、porter の機能仕様、設定仕様、設定の読み込み、送信経路、テスト)

今回の対象範囲: 一定時間内の送信量の制限 (対策元 BL-001)。受信側の処理能力に応じた既存のフロー制御の変更は対象外。

書き込み可能な検討文書: この文書、検討用 Markdown (261216-porter-send-rate-limit-discussion.md)、簡易 ADR (261216-porter-send-rate-limit-lightadr.md)、残課題一覧 (261216-porter-send-rate-limit-backlog.md、必要時)、対策元の残課題一覧 (261214-porter-send-rate-limit-backlog.md)

参照資料と版:

- 対策元の残課題一覧とアドバイザリ (porter 0bd25b3 時点の調査、2026-12-14)
- porter 2fb2818 の [通信方式の機能仕様](../../functional-spec/transport.md)、[配送の機能仕様](../../functional-spec/delivery.md)、[設定仕様](../../config.md)、[送信スレッド](../../../prod/libsrc/porter/thread/potr_send_thread.c)、[送信要求の受付](../../../prod/libsrc/porter/api/potr_service_send.c)

## 観点別の確認

| 観点 | 状態 | 根拠・関連 Q |
| --- | --- | --- |
| 目的・利用者 | 未解決 | [Q-001](261216-porter-send-rate-limit-discussion.md#q-001-送信量の制限を-porter-に組み込むか)、[Q-002](261216-porter-send-rate-limit-discussion.md#q-002-上限の意味と制限の方式) |
| 範囲・境界 | 未解決 | [Q-006](261216-porter-send-rate-limit-discussion.md#q-006-集計する範囲)、[Q-007](261216-porter-send-rate-limit-discussion.md#q-007-対象の通信種別) |
| 入力・根拠 | 未解決 | [Q-003](261216-porter-send-rate-limit-discussion.md#q-003-数える量)、[Q-005](261216-porter-send-rate-limit-discussion.md#q-005-設定の単位と名前)、[Q-008](261216-porter-send-rate-limit-discussion.md#q-008-設定の置き場所と既定値) |
| 整合性・依存関係 | 未解決 | [Q-009](261216-porter-send-rate-limit-discussion.md#q-009-上限を超えたときの呼び出し元への見え方)、[Q-010](261216-porter-send-rate-limit-discussion.md#q-010-着手の時期) |
| 実現性・例外 | 未解決 | [Q-004](261216-porter-send-rate-limit-discussion.md#q-004-制御パケットの扱い)。集中許容量が最大パケット長より小さい場合の検査、待機中の終了処理は版 2 で確認 |
| 受入条件・検証 | 未解決 | 版 1 の回答後に、アドバイザリの試験案を基に確認 |

## 質問一覧

| Q-ID | 論点 | 状態 | 依存・関連 | 反映先の決定 |
| --- | --- | --- | --- | --- |
| [Q-001](261216-porter-send-rate-limit-discussion.md#q-001-送信量の制限を-porter-に組み込むか) | 送信量の制限を porter に組み込むか | 未回答 | なし | 未反映 |
| [Q-002](261216-porter-send-rate-limit-discussion.md#q-002-上限の意味と制限の方式) | 上限の意味と制限の方式 | 未回答 | Q-001 | 未反映 |
| [Q-003](261216-porter-send-rate-limit-discussion.md#q-003-数える量) | 数える量 | 未回答 | Q-001 | 未反映 |
| [Q-004](261216-porter-send-rate-limit-discussion.md#q-004-制御パケットの扱い) | 制御パケットの扱い | 未回答 | Q-002、Q-003 | 未反映 |
| [Q-005](261216-porter-send-rate-limit-discussion.md#q-005-設定の単位と名前) | 設定の単位と名前 | 未回答 | Q-002 | 未反映 |
| [Q-006](261216-porter-send-rate-limit-discussion.md#q-006-集計する範囲) | 集計する範囲 | 未回答 | Q-001 | 未反映 |
| [Q-007](261216-porter-send-rate-limit-discussion.md#q-007-対象の通信種別) | 対象の通信種別 | 未回答 | Q-001 | 未反映 |
| [Q-008](261216-porter-send-rate-limit-discussion.md#q-008-設定の置き場所と既定値) | 設定の置き場所と既定値 | 未回答 | Q-005 | 未反映 |
| [Q-009](261216-porter-send-rate-limit-discussion.md#q-009-上限を超えたときの呼び出し元への見え方) | 上限を超えたときの呼び出し元への見え方 | 未回答 | Q-007 | 未反映 |
| [Q-010](261216-porter-send-rate-limit-discussion.md#q-010-着手の時期) | 着手の時期 | 未回答 | 261212-porter-packet-trace | 未反映 |

## 対象成果物と合意版

最終仕様の設計書: 261216-porter-send-rate-limit-design.md

検討用 Markdown の合意版 (第 1 ゲート): 未確定

最終仕様の合意版 (第 2 ゲート): 未承認

更新予定の成果物: 未確定

受入条件: 未確定

## 経緯

| 日時 (JST) | 出来事 | 内容・参照先 |
| --- | --- | --- |
| 2026-12-16 12:12 | 案件の開始 | 対策元 BL-001 から継続案件として開始。全体管理文書と検討用 Markdown (版 1、Q-001 から Q-010) を作成 |

## 反映と検証の記録

未着手。作業後の対応箇所、検証結果、未完了項目を記録します。
