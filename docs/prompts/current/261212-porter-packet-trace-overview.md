<!--
生成元: agree-before-implement スキル
文書種別: 全体管理文書 (overview)
最終更新日時: 2026-12-12 07:21:55 JST
最終更新エージェント: claude code / セッション ID: session_01KJc53TygMG6ukXUtc5XoEY
稼働 OS: Linux
下流文書: `261212-porter-packet-trace-discussion.md` (検討用 Markdown)、`261212-porter-packet-trace-lightadr.md` (簡易 ADR)、`261212-porter-packet-trace-design.md` (最終仕様)、`261212-porter-packet-trace-backlog.md` (残課題一覧)。未作成の場合や、削除されている場合があります。
再開手順: このファイルを開いたエージェントは、作業の前に agree-before-implement スキルを読み込んでください。同一セッション内で会話の文脈が要約 (コンパクション) された後や、長い中断の後に作業を続ける場合も再開として扱います。この文書と、ユーザーが編集した最新の検討用 Markdown を読み直し、作業 WBS と実態 (対象成果物の内容や差分、生成物、検証結果など) を照合したうえで、`← **CURRENT**` の項目 (並行作業中の待ち状態で `← **CURRENT**` がない場合は実施中 (🔁️) の項目) から再開します。最終更新エージェントのセッション情報や稼働 OS・最終更新日時が参照可能であれば再開時のコンテキストや環境差分の把握に利用し、別エージェントや別環境・別 OS からの引き継ぎ、担当変更によりセッションが見つからない場合も異常とせず、文書の記載から継続してください。`← **CURRENT**` の項目は処理が中止された項目である場合があり、どこまで進んでいたかは文書だけでは分かりません。対象成果物の内容を確認して実施済みの範囲を特定してから、作業を再開してください。`← **CURRENT**` がなく、作業 WBS がすべて完了 (✅) であれば、この案件の合意フローは完了しています。
-->

# 261212 porter 送受信トレース 全体管理

ファイル名: `261212-porter-packet-trace-overview.md`

この文書は、案件の識別、作業 WBS、対象範囲、確認状況、経緯を管理します。質問と回答の本文は検討用 Markdown (`261212-porter-packet-trace-discussion.md`) に、決定事項は簡易 ADR (`261212-porter-packet-trace-lightadr.md`) に記載し、この文書には重複して記載しません。

## 案件の識別

検討 ID: 261212-porter-packet-trace

検討用 Markdown の版: 1

状態: 検討中 (Q-001 から Q-014 の回答待ち)

## 作業 WBS と進捗管理

この案件の作業 WBS です。フェーズ 4 の作業対象は、Q&A の回答に応じて具体化します。

凡例: ⏸️ 未着手、🔁️ 実施中、🚫 ブロック中、⚠️ 要注意、✅ 完了。現在取り組んでいる項目の末尾に `← **CURRENT**` を付けます。

- 🚫 1. 検討用 Markdown のための情報収集と質問の実施
    - ✅ 1.1. 前提条件と要求事項の調査 (既存の `potr_trace.h`、送受信の経路、封緘、スレッド構成、構成ファイル、cplat の部品)
    - ✅ 1.2. 課題・論点の抽出と明確化のための確認項目 ([Q-001](261212-porter-packet-trace-discussion.md#q-001-記録対象の範囲) から [Q-014](261212-porter-packet-trace-discussion.md#q-014-性能の受入条件)) の作成
    - 🚫 1.3. Q&A ターンごとのユーザー回答の受付と記録 (JST 日時、Git ユーザー名または発言者) ← **CURRENT** (ユーザーの回答待ち: [Q-001](261212-porter-packet-trace-discussion.md#q-001-記録対象の範囲) から [Q-014](261212-porter-packet-trace-discussion.md#q-014-性能の受入条件))
    - ⏸️ 1.4. 回答に基づく前提・制約の検証、簡易 ADR (`261212-porter-packet-trace-lightadr.md`) への決定事項の反映、WBS の見直し
- ⏸️ 2. 前提合意と残懸念の解消 (第 1 ゲート: 最終仕様作成への着手)
    - ⏸️ 2.1. 全論点に対する未解決事項および質問の解消確認
    - ⏸️ 2.2. 方針・前提条件の合意確定 (簡易 ADR の決定事項と、根拠となった解決済み Q の回答またはユーザーの明示的な指示との一致を確認し、懸念がないことをもってフェーズ 2 へ着手)
- ⏸️ 3. 最終決定事項 (最終仕様) の作成と承認の受付
    - ⏸️ 3.1. `261212-porter-packet-trace-design.md` の作成
    - ⏸️ 3.2. 最終仕様における受入条件と整合性の確認
    - ⏸️ 3.3. 対話セッションにおける最終仕様 (design.md) の承認の受付 (第 2 ゲート: 作業着手の合意)
- ⏸️ 4. 承認された最終仕様に従った作業の実施
    - ⏸️ 4.1. 機能仕様 (`docs/functional-spec/` の該当文書、README の文書一覧、`docs/functional-spec-guideline.md` の主語表) の更新
    - ⏸️ 4.2. 構成ファイルの仕様 (`docs/config.md`、`prod/sample-config/porter-services.jsonc`) と構成の解析 (`prod/libsrc/porter/protocol/config_*.c`) の更新
    - ⏸️ 4.3. リング バッファー、書き出しスレッド、出力形式の書き出しの実装 (配置先は [Q-011](261212-porter-packet-trace-discussion.md#q-011-部品の配置先) で決定)
    - ⏸️ 4.4. 送受信の記録点の組み込み (`prod/libsrc/porter/infra/potr_socket_io.c`、`prod/libsrc/porter/protocol/packet_seal.c`、受信スレッドなど)
    - ⏸️ 4.5. 公開 API の追加と同期 (`prod/include/`、`test/src/libporter/exportTest/exportTest.cc`、`docs/api.md`) ([Q-006](261212-porter-packet-trace-discussion.md#q-006-指定の手段) の回答により要否が決まる)
    - ⏸️ 4.6. 分析用の付属物の作成 ([Q-012](261212-porter-packet-trace-discussion.md#q-012-分析用の付属物) で決定)
    - ⏸️ 4.7. 単体テストの追加 (`test/` 配下、付属のスクリプトは `bin_test/`)
    - ⏸️ 4.8. 正本ドキュメントおよびコード コメントへの永続的知見の反映 (`docs/architecture.md` など)
    - ⏸️ 4.9. 局所テスト (`make`、`make test`、`.warn` の確認) と、機能仕様の検査 (`python3 app/general/bin/check_functional_spec.py`)、`text_style_jp.py` の実施
    - ⏸️ 4.10. 性能の測定 (`porter-bench`、`bin/porter_bench_ab.py`) と受入条件 ([Q-014](261212-porter-packet-trace-discussion.md#q-014-性能の受入条件)) への適合確認
    - ⏸️ 4.11. 簡易 ADR (`261212-porter-packet-trace-lightadr.md`) の最終確認
    - ⏸️ 4.12. 残課題一覧 (`261212-porter-packet-trace-backlog.md`) の再構築と整理
- ⏸️ 5. 成果物の承認の受付 (第 3 ゲート)
    - ⏸️ 5.1. 成果物・検証結果・残課題の提示
    - ⏸️ 5.2. 対話セッションにおける成果物の承認の受付 (「承認」または「完了」の受領によるスキル完了)

## 対象と参照資料

対象成果物: porter (`app/porter`、リポジトリ `Hondarer/app_porter`) の送受信トレース機能。具体的なファイルは最終仕様で確定します。

今回の対象範囲: 送受信データをバイナリで記録し、後から分析するためのトレース機能の設計と実装。範囲の詳細は [Q-001](261212-porter-packet-trace-discussion.md#q-001-記録対象の範囲)、[Q-010](261212-porter-packet-trace-discussion.md#q-010-異常終了時の記録の保全)、[Q-011](261212-porter-packet-trace-discussion.md#q-011-部品の配置先) で決定します。

書き込み可能な検討文書: この文書、検討用 Markdown (`261212-porter-packet-trace-discussion.md`)、簡易 ADR (`261212-porter-packet-trace-lightadr.md`)

参照資料と版 (porter のコミット `60062b9`、cplat のコミット `4d3c042`):

- `prod/include_internal/porter/infra/potr_trace.h` (既存の文字列のトレース)
- `prod/include_internal/porter/infra/potr_socket_io.h` (ソケットの入出力)
- `prod/include_internal/porter/protocol/packet_seal.h` (封緘と開封)
- `docs/architecture.md` (スレッド構成、送信スレッドのまとめ送り、データフロー)
- `docs/protocol.md` (パケット構造)
- `docs/config.md`、`prod/sample-config/porter-services.jsonc` (構成ファイル)
- `docs/performance-measurement.md`、`bin/porter_bench_ab.py` (性能測定)
- porter の `AGENTS.md` (公開 API と文書の同期、機能仕様の同期)
- cplat の `prod/include/cplat/trace/tracer.h`、`prod/include/cplat/mmap/` (既存の部品)

## 観点別の確認

| 観点 | 状態 | 根拠・関連 Q |
| --- | --- | --- |
| 目的・利用者 | 未解決 | [LADR-001](261212-porter-packet-trace-lightadr.md#ladr-001-ユーザーが示した要求)、[Q-001](261212-porter-packet-trace-discussion.md#q-001-記録対象の範囲) |
| 範囲・境界 | 未解決 | [Q-001](261212-porter-packet-trace-discussion.md#q-001-記録対象の範囲)、[Q-010](261212-porter-packet-trace-discussion.md#q-010-異常終了時の記録の保全)、[Q-011](261212-porter-packet-trace-discussion.md#q-011-部品の配置先) (porter と cplat の境界を含む) |
| 入力・根拠 | 確認済み | 「対象と参照資料」の資料と版 |
| 整合性・依存関係 | 未解決 | [Q-006](261212-porter-packet-trace-discussion.md#q-006-指定の手段) (公開 API と文書の同期)、[Q-013](261212-porter-packet-trace-discussion.md#q-013-機能仕様での扱い) (機能仕様の同期) |
| 実現性・例外 | 未解決 | [Q-002](261212-porter-packet-trace-discussion.md#q-002-記録する位置)、[Q-004](261212-porter-packet-trace-discussion.md#q-004-pcapng-のリンク種別)、[Q-007](261212-porter-packet-trace-discussion.md#q-007-記録領域が満杯のときの扱い)、[Q-009](261212-porter-packet-trace-discussion.md#q-009-ファイルの切り替えと容量の上限) |
| 受入条件・検証 | 未解決 | [Q-014](261212-porter-packet-trace-discussion.md#q-014-性能の受入条件) |

## 質問一覧

各 Q の本文は検討用 Markdown にあります。

| Q-ID | 論点 | 状態 | 依存・関連 | 反映先の決定 |
| --- | --- | --- | --- | --- |
| [Q-001](261212-porter-packet-trace-discussion.md#q-001-記録対象の範囲) | 記録対象の範囲 | 未回答 | Q-002、Q-003 | 未反映 |
| [Q-002](261212-porter-packet-trace-discussion.md#q-002-記録する位置) | 記録する位置 | 未回答 | Q-001、Q-005 | 未反映 |
| [Q-003](261212-porter-packet-trace-discussion.md#q-003-出力形式) | 出力形式 | 未回答 | Q-004、Q-012 | 未反映 |
| [Q-004](261212-porter-packet-trace-discussion.md#q-004-pcapng-のリンク種別) | pcapng のリンク種別 | 未回答 | Q-003 に依存 | 未反映 |
| [Q-005](261212-porter-packet-trace-discussion.md#q-005-詳細度の指定の軸) | 詳細度の指定の軸 | 未回答 | Q-002、Q-006 | 未反映 |
| [Q-006](261212-porter-packet-trace-discussion.md#q-006-指定の手段) | 指定の手段 | 未回答 | Q-005、Q-013 | 未反映 |
| [Q-007](261212-porter-packet-trace-discussion.md#q-007-記録領域が満杯のときの扱い) | 記録領域が満杯のときの扱い | 未回答 | Q-010、Q-014 | 未反映 |
| [Q-008](261212-porter-packet-trace-discussion.md#q-008-出力ファイルの単位) | 出力ファイルの単位 | 未回答 | Q-009 | 未反映 |
| [Q-009](261212-porter-packet-trace-discussion.md#q-009-ファイルの切り替えと容量の上限) | ファイルの切り替えと容量の上限 | 未回答 | Q-008 | 未反映 |
| [Q-010](261212-porter-packet-trace-discussion.md#q-010-異常終了時の記録の保全) | 異常終了時の記録の保全 | 未回答 | Q-007 | 未反映 |
| [Q-011](261212-porter-packet-trace-discussion.md#q-011-部品の配置先) | 部品の配置先 | 未回答 | Q-001 | 未反映 |
| [Q-012](261212-porter-packet-trace-discussion.md#q-012-分析用の付属物) | 分析用の付属物 | 未回答 | Q-003、Q-004 | 未反映 |
| [Q-013](261212-porter-packet-trace-discussion.md#q-013-機能仕様での扱い) | 機能仕様での扱い | 未回答 | Q-006 | 未反映 |
| [Q-014](261212-porter-packet-trace-discussion.md#q-014-性能の受入条件) | 性能の受入条件 | 未回答 | Q-003、Q-007、Q-012 | 未反映 |

## 対象成果物と合意版

最終決定事項 (最終仕様) の設計書: `261212-porter-packet-trace-design.md`

検討用 Markdown の合意版 (第 1 ゲート): 未確定 (残懸念なし確認時に確定)

最終仕様 (design.md) の合意版 (第 2 ゲート): 未承認

更新予定の成果物: 未確定

受入条件: 未確定

## 経緯

| 日時 (JST) | 出来事 | 内容・参照先 |
| --- | --- | --- |
| 2026-12-12 07:21 | 案件の開始 | 全体管理文書、検討用 Markdown (版 1、Q-001 から Q-014)、簡易 ADR (LADR-001) を作成 |

## 反映と検証の記録

未着手。作業後の対応箇所、検証結果、未完了項目を記録します。
