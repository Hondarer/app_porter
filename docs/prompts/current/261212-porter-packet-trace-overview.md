<!--
生成元: agree-before-implement スキル
文書種別: 全体管理文書 (overview)
最終更新日時: 2026-12-13 08:15:21 JST
最終更新エージェント: claude code (session_01KJc53T1R1GDcwNHSVt5a4a)
稼働 OS: Linux (WSL)
下流文書: `261212-porter-packet-trace-discussion.md` (検討用 Markdown)、`261212-porter-packet-trace-lightadr.md` (簡易 ADR)、`261212-porter-packet-trace-design.md` (最終仕様)、`261212-porter-packet-trace-backlog.md` (残課題一覧)。未作成の場合や、削除されている場合があります。
再開手順: このファイルを開いたエージェントは、作業の前に agree-before-implement スキルを読み込んでください。同一セッション内で会話の文脈が要約 (コンパクション) された後や、長い中断の後に作業を続ける場合も再開として扱います。この文書と、ユーザーが編集した最新の検討用 Markdown を読み直し、作業 WBS と実態 (対象成果物の内容や差分、生成物、検証結果など) を照合したうえで、`← **CURRENT**` の項目 (並行作業中の待ち状態で `← **CURRENT**` がない場合は実施中 (🔁️) の項目) から再開します。最終更新エージェントのセッション情報や稼働 OS・最終更新日時が参照可能であれば再開時のコンテキストや環境差分の把握に利用し、別エージェントや別環境・別 OS からの引き継ぎ、担当変更によりセッションが見つからない場合も異常とせず、文書の記載から継続してください。`← **CURRENT**` の項目は処理が中止された項目である場合があり、どこまで進んでいたかは文書だけでは分かりません。対象成果物の内容を確認して実施済みの範囲を特定してから、作業を再開してください。`← **CURRENT**` がなく、作業 WBS がすべて完了 (✅) であれば、この案件の合意フローは完了しています。
-->

# 261212 porter 送受信トレース 全体管理

## 案件の識別

検討 ID: 261212-porter-packet-trace

検討用 Markdown の版: 13

状態: 検討中 (改訂した最終仕様のレビューの指摘から追加の質問を作成中)

## 作業 WBS と進捗管理

この案件の作業 WBS です。項目 4 は最終仕様の承認後に着手します。

凡例: ⏸️ 未着手、🔁️ 実施中、🚫 ブロック中、⚠️ 要注意、✅ 完了。現在取り組んでいる項目の末尾に `← **CURRENT**` を付けます。

- ✅ 1. 検討用 Markdown のための情報収集と質問の実施
    - ✅ 1.1. 前提条件と要求事項の調査 (既存の `potr_trace.h`、送受信の経路、封緘、スレッド構成、構成ファイル、cplat の部品)
    - ✅ 1.2. 初版の質問案を作成
    - ✅ 1.3. 現行仕様と照合し、回答前に質問と受入条件案を見直す
    - ✅ 1.4. 版 2 の回答 23 件の受付と記録
    - ✅ 1.5. 版 2 の回答の検証、簡易 ADR への反映と追加質問の作成
    - ✅ 1.6. 版 3 の追加回答の受付と検証、版 4 の質問作成
    - ✅ 1.7. 版 4 の回答の検証と版 5 の質問作成
    - ✅ 1.8. 版 5 の回答の検証と版 6 の質問作成
    - ✅ 1.9. 版 6 の回答の検証と版 7 の質問作成
    - ✅ 1.10. 版 7 の回答の検証と版 8 の質問作成
    - ✅ 1.11. 版 8 の回答の受付と検証
    - ✅ 1.12. 版 9 の最終仕様のレビュー (Fable、読み取りだけ) と、版 10 の質問 (Q-063 から Q-080) の作成
    - ✅ 1.13. 版 10 の回答の受付と検証 (Q-063 から Q-080 を解決済み。Q-063 と Q-064 のプロトコルの改善の詳細を版 11 の質問へ)
    - ✅ 1.14. 版 11 の回答の受付と検証 ([Q-081](261212-porter-packet-trace-discussion.md#q-081-抑制の理由を区別するパケットの形式) から [Q-084](261212-porter-packet-trace-discussion.md#q-084-送出上限を使わない受信側のトレースによる要求))
    - ✅ 1.15. 版 9 のレビューで「実装中に決めてよい」とされた点の再確認と、版 12 の質問 (Q-085 から Q-092) の作成
    - ✅ 1.16. 版 12 の回答の受付と検証 ([Q-085](261212-porter-packet-trace-discussion.md#q-085-close-での記録の受付終了の位置) から [Q-092](261212-porter-packet-trace-discussion.md#q-092-解析手段の形))
    - ✅ 1.17. 版 13 の回答の受付と検証 ([Q-093](261212-porter-packet-trace-discussion.md#q-093-wireshark-の解析器の検証方法))
- ✅ 2. 前提合意と残懸念の解消 (第 1 ゲート: 最終仕様作成への着手)
    - ✅ 2.1. 全論点に対する未解決事項および質問の解消確認
    - ✅ 2.2. 方針・前提条件の合意確定 (簡易 ADR の決定事項と、根拠となった解決済み Q の回答またはユーザーの明示的な指示との一致を確認し、懸念がないことをもってフェーズ 2 へ着手)
- 🔁️ 3. 最終決定事項 (最終仕様) の作成と承認の受付
    - ✅ 3.1. `261212-porter-packet-trace-design.md` の作成 (版 9 で作成済み。版 10 から版 13 の回答を反映して改める。`docs/protocol.md` とプロトコルの実装、cplat の所有者だけが読み書きできるファイルの API と mock を成果物の表に加える、Wireshark の Lua の解析器と `tshark` のテスト、CI のコンテナーへの `tshark` の追加も加える)
    - 🔁️ 3.2. 最終仕様における受入条件と整合性の確認 (Fable による改訂版のレビューを含む)。Fable のレビューで承認前の指摘 5 件 (送出上限による停止とトレースの要求の関係、状態 5 による要求の取り消し、アンロード前の待ち方、CLI の置き換え後の権限、性能の判定の基準) が見つかり、版 14 の質問を作成中 ← **CURRENT**
    - ⏸️ 3.3. 第 2 ゲート (最終仕様の承認待ち)
- ⏸️ 4. 承認された最終仕様に従った作業の実施
    - ⏸️ 4.1. 独立した通信記録の機能仕様、docs/functional-spec/README.md、docs/functional-spec-guideline.md の主語表を更新
    - ⏸️ 4.2. 構成ファイルの仕様 (`docs/config.md`、`prod/sample-config/porter-services.jsonc`) と構成の解析 (`prod/libsrc/porter/protocol/config_*.c`) の更新
    - ⏸️ 4.2a. トレース専用ファイルの定期確認と対象サービスの設定を変更する CLI の実装 (prod/src/cmd/ 配下)
    - ⏸️ 4.3. 記録の保持とファイル出力の実装 (配置先は [Q-022](261212-porter-packet-trace-discussion.md#q-022-部品の配置先) で決定)
    - ⏸️ 4.4. 送受信の記録点の組み込み (`prod/libsrc/porter/infra/potr_socket_io.c`、`prod/libsrc/porter/protocol/packet_seal.c`、受信スレッドなど)
    - ⏸️ 4.5. potr_service_open() の 6 引数化、prod/ と test/ の呼び出し元の移行と再ビルド、prod/include/、test/src/libporter/exportTest/exportTest.cc、docs/api.md の同期 ([Q-039](261212-porter-packet-trace-discussion.md#q-039-引数の省略と既存コードの互換性))
    - ⏸️ 4.6. pcapng の形式仕様、解析手段、再送と記録欠落の集計ツールの作成 ([Q-019](261212-porter-packet-trace-discussion.md#q-019-分析用の付属物) で決定)
    - ⏸️ 4.7. 単体テストの追加 (`test/` 配下、付属のスクリプトは `bin_test/`)
    - ⏸️ 4.8. 正本ドキュメントおよびコード コメントへの永続的知見の反映 (`docs/architecture.md` など)
    - ⏸️ 4.9. 局所テスト (`make`、`make test`、`.warn` の確認) と、機能仕様の検査 (`python3 app/general/bin/check_functional_spec.py`)、`text_style_jp.py` の実施
    - ⏸️ 4.10. 性能の測定 (`porter-bench`、`bin/porter_bench_ab.py`) と受入条件 ([Q-021](261212-porter-packet-trace-discussion.md#q-021-性能の受入条件)) への適合確認
    - ⏸️ 4.11. 簡易 ADR (`261212-porter-packet-trace-lightadr.md`) の最終確認
    - ⏸️ 4.12. 残課題一覧 (`261212-porter-packet-trace-backlog.md`) の再構築と整理
- ⏸️ 5. 成果物の承認の受付 (第 3 ゲート)
    - ⏸️ 5.1. 成果物・検証結果・残課題の提示
    - ⏸️ 5.2. 対話セッションにおける成果物の承認の受付 (「承認」または「完了」の受領によるスキル完了)

## 対象と参照資料

対象成果物: porter (`app/porter`、リポジトリ `Hondarer/app_porter`) の送受信トレース機能。具体的なファイルは最終仕様で確定します。

第 1 ゲートを通過しました。最終仕様の承認までは、検討記録と最終仕様だけを更新します。

書き込み可能な検討文書: この文書、検討用 Markdown (`261212-porter-packet-trace-discussion.md`)、簡易 ADR (`261212-porter-packet-trace-lightadr.md`)

参照資料と版 (porter のコミット `7ce448a`、cplat のコミット `af2ececd`):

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

Table: 要件を確定するための確認状況

| 観点 | 状態 | 根拠・関連 Q |
| --- | --- | --- |
| 目的・利用者 | 確認済み | OSS の利用者が通信障害を事後に調べる際の粒度を確認しました。[Q-001](261212-porter-packet-trace-discussion.md#q-001-送受信を数える単位) 〜 [Q-003](261212-porter-packet-trace-discussion.md#q-003-メタデータで追える範囲) |
| 範囲・境界 | 確認済み | 抑制の範囲は [Q-055](261212-porter-packet-trace-discussion.md#q-055-抑制する通信の範囲)、既定のメモリ容量と本文の長さは [Q-048](261212-porter-packet-trace-discussion.md#q-048-未出力の記録に使う既定容量)、[Q-049](261212-porter-packet-trace-discussion.md#q-049-先頭だけを記録する長さ)、容量の指定は [Q-043](261212-porter-packet-trace-discussion.md#q-043-ファイル容量の指定) 〜 [Q-045](261212-porter-packet-trace-discussion.md#q-045-未出力の記録のメモリ上限)、変更対象は [Q-038](261212-porter-packet-trace-discussion.md#q-038-実行中に変更できる項目)、制御種別は [Q-029](261212-porter-packet-trace-discussion.md#q-029-本文の保存を許可できる制御種別)、本文の扱いは [Q-004](261212-porter-packet-trace-discussion.md#q-004-初期状態) 〜 [Q-007](261212-porter-packet-trace-discussion.md#q-007-記録する位置)、共通化と機能分類は [Q-022](261212-porter-packet-trace-discussion.md#q-022-部品の配置先) 〜 [Q-023](261212-porter-packet-trace-discussion.md#q-023-機能仕様での扱い) |
| 入力・根拠 | 確認済み | 初回の要求と今回の目標は LADR-001、LADR-002 に記録。参照版は上記のとおり |
| 整合性・依存関係 | 確認済み | 版 10 と版 11 の回答で、抑制の理由をプロトコルで区別する形式と送信側の扱いが決まりました ([Q-081](261212-porter-packet-trace-discussion.md#q-081-抑制の理由を区別するパケットの形式) から [Q-084](261212-porter-packet-trace-discussion.md#q-084-送出上限を使わない受信側のトレースによる要求))。版 10 のそのほかの未定義の点は解決しました ([Q-063](261212-porter-packet-trace-discussion.md#q-063-相手へ抑制を要求する経路) から [Q-080](261212-porter-packet-trace-discussion.md#q-080-専用ファイル名の大文字と小文字))。 抑制と解除の使用率は [Q-060](261212-porter-packet-trace-discussion.md#q-060-送出を抑制する使用率)、[Q-061](261212-porter-packet-trace-discussion.md#q-061-送出の抑制を解除する使用率)、満杯時の優先順位は [Q-054](261212-porter-packet-trace-discussion.md#q-054-満杯時の記録の優先順位)、未対応の形式は [Q-051](261212-porter-packet-trace-discussion.md#q-051-未知の記録形式の扱い)、公開 API と命名は [Q-039](261212-porter-packet-trace-discussion.md#q-039-引数の省略と既存コードの互換性)、[Q-040](261212-porter-packet-trace-discussion.md#q-040-末尾が-jsonc-以外のファイル名)、専用ファイルの指定と権限は [Q-031](261212-porter-packet-trace-discussion.md#q-031-専用ファイルの命名)、[Q-036](261212-porter-packet-trace-discussion.md#q-036-直接開く場合の指定方法)、[Q-037](261212-porter-packet-trace-discussion.md#q-037-専用ファイルの変更権限)、現行仕様との整合は [Q-024](261212-porter-packet-trace-discussion.md#q-024-実行中の設定の読み込み元) 〜 [Q-028](261212-porter-packet-trace-discussion.md#q-028-設定ファイルを使わないサービス)、設定の変更時点は [Q-008](261212-porter-packet-trace-discussion.md#q-008-指定の手段)、形式と解析方法は [Q-018](261212-porter-packet-trace-discussion.md#q-018-出力形式) 〜 [Q-020](261212-porter-packet-trace-discussion.md#q-020-pcapng-のリンク種別) |
| 実現性・例外 | 確認済み | 版 12 の質問 ([Q-085](261212-porter-packet-trace-discussion.md#q-085-close-での記録の受付終了の位置) から [Q-092](261212-porter-packet-trace-discussion.md#q-092-解析手段の形)) は解決しました。Wireshark の解析器の検証方法は [Q-093](261212-porter-packet-trace-discussion.md#q-093-wireshark-の解析器の検証方法) で決まりました。 版 10 と版 11 の回答で、抑制の理由をプロトコルで区別する形式と送信側の扱いが決まりました ([Q-081](261212-porter-packet-trace-discussion.md#q-081-抑制の理由を区別するパケットの形式) から [Q-084](261212-porter-packet-trace-discussion.md#q-084-送出上限を使わない受信側のトレースによる要求))。版 10 のそのほかの未定義の点は解決しました ([Q-063](261212-porter-packet-trace-discussion.md#q-063-相手へ抑制を要求する経路) から [Q-080](261212-porter-packet-trace-discussion.md#q-080-専用ファイル名の大文字と小文字))。 計測開始は [Q-062](261212-porter-packet-trace-discussion.md#q-062-通信中の一秒の計測開始)、停滞時と終了時の扱いは [Q-056](261212-porter-packet-trace-discussion.md#q-056-書き出しが進まないときの扱い) 〜 [Q-059](261212-porter-packet-trace-discussion.md#q-059-記録終了の失敗の通知先)、終了待ちは [Q-050](261212-porter-packet-trace-discussion.md#q-050-終了時に書き込みが戻らない場合)、保存済みの世代と未出力分は [Q-041](261212-porter-packet-trace-discussion.md#q-041-保存先を変更する境界)、[Q-042](261212-porter-packet-trace-discussion.md#q-042-容量を引き下げたときの既存記録)、確認間隔と失敗時の扱いは [Q-032](261212-porter-packet-trace-discussion.md#q-032-変更の確認間隔) 〜 [Q-035](261212-porter-packet-trace-discussion.md#q-035-設定の復旧後の再開)、関連する回答は [Q-027](261212-porter-packet-trace-discussion.md#q-027-再読み込み時の不正な設定)、過負荷、出力障害、保存先の保護、終了時の扱いは [Q-009](261212-porter-packet-trace-discussion.md#q-009-記録領域が満杯のときの扱い) 〜 [Q-017](261212-porter-packet-trace-discussion.md#q-017-異常終了時の記録の保全) |
| 受入条件・検証 | 確認済み | 版 12 の質問 ([Q-085](261212-porter-packet-trace-discussion.md#q-085-close-での記録の受付終了の位置) から [Q-092](261212-porter-packet-trace-discussion.md#q-092-解析手段の形)) は解決しました。Wireshark の解析器の検証方法は [Q-093](261212-porter-packet-trace-discussion.md#q-093-wireshark-の解析器の検証方法) で決まりました。 版 10 と版 11 の回答で、抑制の理由をプロトコルで区別する形式と送信側の扱いが決まりました ([Q-081](261212-porter-packet-trace-discussion.md#q-081-抑制の理由を区別するパケットの形式) から [Q-084](261212-porter-packet-trace-discussion.md#q-084-送出上限を使わない受信側のトレースによる要求))。版 10 のそのほかの未定義の点は解決しました ([Q-063](261212-porter-packet-trace-discussion.md#q-063-相手へ抑制を要求する経路) から [Q-080](261212-porter-packet-trace-discussion.md#q-080-専用ファイル名の大文字と小文字))。 しきい値と計測開始は [Q-060](261212-porter-packet-trace-discussion.md#q-060-送出を抑制する使用率) 〜 [Q-062](261212-porter-packet-trace-discussion.md#q-062-通信中の一秒の計測開始)、停止と復旧の判定は [Q-056](261212-porter-packet-trace-discussion.md#q-056-書き出しが進まないときの扱い) 〜 [Q-059](261212-porter-packet-trace-discussion.md#q-059-記録終了の失敗の通知先)、測定条件は [Q-052](261212-porter-packet-trace-discussion.md#q-052-低下率を判定する測定条件)、[Q-053](261212-porter-packet-trace-discussion.md#q-053-性能測定での無効状態)、再送と時刻は [Q-046](261212-porter-packet-trace-discussion.md#q-046-再送の集計根拠)、[Q-047](261212-porter-packet-trace-discussion.md#q-047-観測時刻の基準)。下記の検証案と [Q-021](261212-porter-packet-trace-discussion.md#q-021-性能の受入条件) の低下率の上限を [Q-030](261212-porter-packet-trace-discussion.md#q-030-無効時に許容する低下率) で確認しました。 |

## 質問一覧

版 9 で全 62 件の回答を検証しました。各判断の反映先を次の表に示します。

Table: 版 9 の質問と関連する判断

| Q-ID | 論点 | 状態 | 依存・関連 | 反映先の決定 |
| --- | --- | --- | --- | --- |
| [Q-001](261212-porter-packet-trace-discussion.md#q-001-送受信を数える単位) | 送受信を数える単位 | 解決済み | [Q-002](261212-porter-packet-trace-discussion.md#q-002-記録対象の範囲)、[Q-003](261212-porter-packet-trace-discussion.md#q-003-メタデータで追える範囲) | LADR-003 |
| [Q-002](261212-porter-packet-trace-discussion.md#q-002-記録対象の範囲) | 記録対象の範囲 | 解決済み | [Q-001](261212-porter-packet-trace-discussion.md#q-001-送受信を数える単位)、[Q-003](261212-porter-packet-trace-discussion.md#q-003-メタデータで追える範囲) | LADR-003 |
| [Q-003](261212-porter-packet-trace-discussion.md#q-003-メタデータで追える範囲) | メタデータで追える範囲 | 解決済み | [Q-001](261212-porter-packet-trace-discussion.md#q-001-送受信を数える単位)、[Q-005](261212-porter-packet-trace-discussion.md#q-005-詳細度の指定の軸)、[Q-011](261212-porter-packet-trace-discussion.md#q-011-記録の欠落の通知) | LADR-003 |
| [Q-004](261212-porter-packet-trace-discussion.md#q-004-初期状態) | 初期状態 | 解決済み | [Q-005](261212-porter-packet-trace-discussion.md#q-005-詳細度の指定の軸)、[Q-008](261212-porter-packet-trace-discussion.md#q-008-指定の手段) | LADR-004 |
| [Q-005](261212-porter-packet-trace-discussion.md#q-005-詳細度の指定の軸) | 詳細度の指定の軸 | 解決済み | [Q-007](261212-porter-packet-trace-discussion.md#q-007-記録する位置)、[Q-004](261212-porter-packet-trace-discussion.md#q-004-初期状態)、[Q-006](261212-porter-packet-trace-discussion.md#q-006-本文を保存できる種別) | LADR-004 |
| [Q-006](261212-porter-packet-trace-discussion.md#q-006-本文を保存できる種別) | 本文を保存できる種別 | 解決済み | [Q-007](261212-porter-packet-trace-discussion.md#q-007-記録する位置)、[Q-005](261212-porter-packet-trace-discussion.md#q-005-詳細度の指定の軸)、[Q-013](261212-porter-packet-trace-discussion.md#q-013-記録ファイルの保護) | LADR-004 |
| [Q-007](261212-porter-packet-trace-discussion.md#q-007-記録する位置) | 記録する位置 | 解決済み | [Q-005](261212-porter-packet-trace-discussion.md#q-005-詳細度の指定の軸)、[Q-004](261212-porter-packet-trace-discussion.md#q-004-初期状態)、[Q-006](261212-porter-packet-trace-discussion.md#q-006-本文を保存できる種別) | LADR-004 |
| [Q-008](261212-porter-packet-trace-discussion.md#q-008-指定の手段) | 指定の手段 | 解決済み | [Q-005](261212-porter-packet-trace-discussion.md#q-005-詳細度の指定の軸)、[Q-012](261212-porter-packet-trace-discussion.md#q-012-出力ファイルの単位)、[Q-004](261212-porter-packet-trace-discussion.md#q-004-初期状態) | LADR-005 |
| [Q-009](261212-porter-packet-trace-discussion.md#q-009-記録領域が満杯のときの扱い) | 記録領域が満杯のときの扱い | 解決済み | [Q-010](261212-porter-packet-trace-discussion.md#q-010-出力障害時の通信)、[Q-011](261212-porter-packet-trace-discussion.md#q-011-記録の欠落の通知) | LADR-006 |
| [Q-010](261212-porter-packet-trace-discussion.md#q-010-出力障害時の通信) | 出力障害時の通信 | 解決済み | [Q-009](261212-porter-packet-trace-discussion.md#q-009-記録領域が満杯のときの扱い)、[Q-015](261212-porter-packet-trace-discussion.md#q-015-ファイルの切り替えと容量の上限)、[Q-011](261212-porter-packet-trace-discussion.md#q-011-記録の欠落の通知) | LADR-006 |
| [Q-011](261212-porter-packet-trace-discussion.md#q-011-記録の欠落の通知) | 記録の欠落の通知 | 解決済み | [Q-009](261212-porter-packet-trace-discussion.md#q-009-記録領域が満杯のときの扱い)、[Q-010](261212-porter-packet-trace-discussion.md#q-010-出力障害時の通信)、[Q-021](261212-porter-packet-trace-discussion.md#q-021-性能の受入条件) | LADR-006 |
| [Q-012](261212-porter-packet-trace-discussion.md#q-012-出力ファイルの単位) | 出力ファイルの単位 | 解決済み | [Q-015](261212-porter-packet-trace-discussion.md#q-015-ファイルの切り替えと容量の上限)、[Q-013](261212-porter-packet-trace-discussion.md#q-013-記録ファイルの保護) | LADR-007 |
| [Q-013](261212-porter-packet-trace-discussion.md#q-013-記録ファイルの保護) | 記録ファイルの保護 | 解決済み | [Q-012](261212-porter-packet-trace-discussion.md#q-012-出力ファイルの単位)、[Q-010](261212-porter-packet-trace-discussion.md#q-010-出力障害時の通信)、[Q-014](261212-porter-packet-trace-discussion.md#q-014-保存先の閲覧権限) | LADR-007 |
| [Q-014](261212-porter-packet-trace-discussion.md#q-014-保存先の閲覧権限) | 保存先の閲覧権限 | 解決済み | [Q-006](261212-porter-packet-trace-discussion.md#q-006-本文を保存できる種別)、[Q-010](261212-porter-packet-trace-discussion.md#q-010-出力障害時の通信)、[Q-013](261212-porter-packet-trace-discussion.md#q-013-記録ファイルの保護) | LADR-007 |
| [Q-015](261212-porter-packet-trace-discussion.md#q-015-ファイルの切り替えと容量の上限) | ファイルの切り替えと容量の上限 | 解決済み | [Q-012](261212-porter-packet-trace-discussion.md#q-012-出力ファイルの単位)、[Q-010](261212-porter-packet-trace-discussion.md#q-010-出力障害時の通信) | LADR-007 |
| [Q-016](261212-porter-packet-trace-discussion.md#q-016-正常終了時の未出力分) | 正常終了時の未出力分 | 解決済み | [Q-017](261212-porter-packet-trace-discussion.md#q-017-異常終了時の記録の保全)、[Q-011](261212-porter-packet-trace-discussion.md#q-011-記録の欠落の通知) | LADR-008 |
| [Q-017](261212-porter-packet-trace-discussion.md#q-017-異常終了時の記録の保全) | 異常終了時の記録の保全 | 解決済み | [Q-011](261212-porter-packet-trace-discussion.md#q-011-記録の欠落の通知)、[Q-016](261212-porter-packet-trace-discussion.md#q-016-正常終了時の未出力分) | LADR-008 |
| [Q-018](261212-porter-packet-trace-discussion.md#q-018-出力形式) | 出力形式 | 解決済み | [Q-020](261212-porter-packet-trace-discussion.md#q-020-pcapng-のリンク種別)、[Q-019](261212-porter-packet-trace-discussion.md#q-019-分析用の付属物)、[Q-021](261212-porter-packet-trace-discussion.md#q-021-性能の受入条件) | LADR-009 |
| [Q-019](261212-porter-packet-trace-discussion.md#q-019-分析用の付属物) | 分析用の付属物 | 解決済み | [Q-018](261212-porter-packet-trace-discussion.md#q-018-出力形式)、[Q-020](261212-porter-packet-trace-discussion.md#q-020-pcapng-のリンク種別)、[Q-003](261212-porter-packet-trace-discussion.md#q-003-メタデータで追える範囲)、[Q-011](261212-porter-packet-trace-discussion.md#q-011-記録の欠落の通知) | LADR-009 |
| [Q-020](261212-porter-packet-trace-discussion.md#q-020-pcapng-のリンク種別) | pcapng のリンク種別 | 解決済み | [Q-018](261212-porter-packet-trace-discussion.md#q-018-出力形式)、[Q-019](261212-porter-packet-trace-discussion.md#q-019-分析用の付属物) | LADR-009 |
| [Q-021](261212-porter-packet-trace-discussion.md#q-021-性能の受入条件) | 性能の受入条件 | 解決済み | [Q-005](261212-porter-packet-trace-discussion.md#q-005-詳細度の指定の軸)、[Q-009](261212-porter-packet-trace-discussion.md#q-009-記録領域が満杯のときの扱い)、[Q-011](261212-porter-packet-trace-discussion.md#q-011-記録の欠落の通知) | LADR-010 |
| [Q-022](261212-porter-packet-trace-discussion.md#q-022-部品の配置先) | 部品の配置先 | 解決済み | [Q-018](261212-porter-packet-trace-discussion.md#q-018-出力形式)、[Q-009](261212-porter-packet-trace-discussion.md#q-009-記録領域が満杯のときの扱い) | LADR-011 |
| [Q-023](261212-porter-packet-trace-discussion.md#q-023-機能仕様での扱い) | 機能仕様での扱い | 解決済み | [Q-002](261212-porter-packet-trace-discussion.md#q-002-記録対象の範囲)、[Q-008](261212-porter-packet-trace-discussion.md#q-008-指定の手段) | LADR-012 |
| [Q-024](261212-porter-packet-trace-discussion.md#q-024-実行中の設定の読み込み元) | 実行中の設定の読み込み元 | 解決済み | [Q-008](261212-porter-packet-trace-discussion.md#q-008-指定の手段) | LADR-005 |
| [Q-025](261212-porter-packet-trace-discussion.md#q-025-変更を反映する契機) | 変更を反映する契機 | 解決済み | [Q-008](261212-porter-packet-trace-discussion.md#q-008-指定の手段) | LADR-005 |
| [Q-026](261212-porter-packet-trace-discussion.md#q-026-構成変更用の-cli) | 構成変更用の CLI | 解決済み | [Q-008](261212-porter-packet-trace-discussion.md#q-008-指定の手段) | LADR-005 |
| [Q-027](261212-porter-packet-trace-discussion.md#q-027-再読み込み時の不正な設定) | 再読み込み時の不正な設定 | 解決済み | [Q-008](261212-porter-packet-trace-discussion.md#q-008-指定の手段) | LADR-013 |
| [Q-028](261212-porter-packet-trace-discussion.md#q-028-設定ファイルを使わないサービス) | 設定ファイルを使わないサービス | 解決済み | [Q-008](261212-porter-packet-trace-discussion.md#q-008-指定の手段) | LADR-005 |
| [Q-029](261212-porter-packet-trace-discussion.md#q-029-本文の保存を許可できる制御種別) | 本文の保存を許可できる制御種別 | 解決済み | [Q-006](261212-porter-packet-trace-discussion.md#q-006-本文を保存できる種別) | LADR-004 |
| [Q-030](261212-porter-packet-trace-discussion.md#q-030-無効時に許容する低下率) | 無効時に許容する低下率 | 解決済み | [Q-021](261212-porter-packet-trace-discussion.md#q-021-性能の受入条件) | LADR-010 |
| [Q-031](261212-porter-packet-trace-discussion.md#q-031-専用ファイルの命名) | 専用ファイルの命名 | 解決済み | [Q-024](261212-porter-packet-trace-discussion.md#q-024-実行中の設定の読み込み元) | LADR-005 |
| [Q-032](261212-porter-packet-trace-discussion.md#q-032-変更の確認間隔) | 変更の確認間隔 | 解決済み | [Q-025](261212-porter-packet-trace-discussion.md#q-025-変更を反映する契機) | LADR-005 |
| [Q-033](261212-porter-packet-trace-discussion.md#q-033-直前の設定を維持する条件) | 直前の設定を維持する条件 | 解決済み | [Q-027](261212-porter-packet-trace-discussion.md#q-027-再読み込み時の不正な設定) | LADR-013 |
| [Q-034](261212-porter-packet-trace-discussion.md#q-034-旧設定を維持する時間) | 旧設定を維持する時間 | 解決済み | [Q-027](261212-porter-packet-trace-discussion.md#q-027-再読み込み時の不正な設定) | LADR-013 |
| [Q-035](261212-porter-packet-trace-discussion.md#q-035-設定の復旧後の再開) | 設定の復旧後の再開 | 解決済み | [Q-027](261212-porter-packet-trace-discussion.md#q-027-再読み込み時の不正な設定) | LADR-013 |
| [Q-036](261212-porter-packet-trace-discussion.md#q-036-直接開く場合の指定方法) | 直接開く場合の指定方法 | 解決済み | [Q-028](261212-porter-packet-trace-discussion.md#q-028-設定ファイルを使わないサービス) | LADR-014 |
| [Q-037](261212-porter-packet-trace-discussion.md#q-037-専用ファイルの変更権限) | 専用ファイルの変更権限 | 解決済み | [Q-024](261212-porter-packet-trace-discussion.md#q-024-実行中の設定の読み込み元) | LADR-005 |
| [Q-038](261212-porter-packet-trace-discussion.md#q-038-実行中に変更できる項目) | 実行中に変更できる項目 | 解決済み | [Q-025](261212-porter-packet-trace-discussion.md#q-025-変更を反映する契機) | LADR-005 |
| [Q-039](261212-porter-packet-trace-discussion.md#q-039-引数の省略と既存コードの互換性) | 引数の省略と既存コードの互換性 | 解決済み | [Q-036](261212-porter-packet-trace-discussion.md#q-036-直接開く場合の指定方法) | LADR-014 |
| [Q-040](261212-porter-packet-trace-discussion.md#q-040-末尾が-jsonc-以外のファイル名) | 末尾が jsonc 以外のファイル名 | 解決済み | [Q-031](261212-porter-packet-trace-discussion.md#q-031-専用ファイルの命名) | LADR-005 |
| [Q-041](261212-porter-packet-trace-discussion.md#q-041-保存先を変更する境界) | 保存先を変更する境界 | 解決済み | [Q-038](261212-porter-packet-trace-discussion.md#q-038-実行中に変更できる項目) | LADR-007 |
| [Q-042](261212-porter-packet-trace-discussion.md#q-042-容量を引き下げたときの既存記録) | 容量を引き下げたときの既存記録 | 解決済み | [Q-038](261212-porter-packet-trace-discussion.md#q-038-実行中に変更できる項目) | LADR-007 |
| [Q-043](261212-porter-packet-trace-discussion.md#q-043-ファイル容量の指定) | ファイル容量の指定 | 解決済み | [Q-015](261212-porter-packet-trace-discussion.md#q-015-ファイルの切り替えと容量の上限) | LADR-007 |
| [Q-044](261212-porter-packet-trace-discussion.md#q-044-保存世代数の指定) | 保存世代数の指定 | 解決済み | [Q-015](261212-porter-packet-trace-discussion.md#q-015-ファイルの切り替えと容量の上限) | LADR-007 |
| [Q-045](261212-porter-packet-trace-discussion.md#q-045-未出力の記録のメモリ上限) | 未出力の記録のメモリ上限 | 解決済み | [Q-009](261212-porter-packet-trace-discussion.md#q-009-記録領域が満杯のときの扱い) | LADR-006 |
| [Q-046](261212-porter-packet-trace-discussion.md#q-046-再送の集計根拠) | 再送の集計根拠 | 解決済み | [Q-019](261212-porter-packet-trace-discussion.md#q-019-分析用の付属物) | LADR-009 |
| [Q-047](261212-porter-packet-trace-discussion.md#q-047-観測時刻の基準) | 観測時刻の基準 | 解決済み | [Q-003](261212-porter-packet-trace-discussion.md#q-003-メタデータで追える範囲) | LADR-003 |
| [Q-048](261212-porter-packet-trace-discussion.md#q-048-未出力の記録に使う既定容量) | 未出力の記録に使う既定容量 | 解決済み | [Q-045](261212-porter-packet-trace-discussion.md#q-045-未出力の記録のメモリ上限) | LADR-006 |
| [Q-049](261212-porter-packet-trace-discussion.md#q-049-先頭だけを記録する長さ) | 先頭だけを記録する長さ | 解決済み | [Q-005](261212-porter-packet-trace-discussion.md#q-005-詳細度の指定の軸) | LADR-004 |
| [Q-050](261212-porter-packet-trace-discussion.md#q-050-終了時に書き込みが戻らない場合) | 終了時に書き込みが戻らない場合 | 解決済み | [Q-016](261212-porter-packet-trace-discussion.md#q-016-正常終了時の未出力分) | LADR-008 |
| [Q-051](261212-porter-packet-trace-discussion.md#q-051-未知の記録形式の扱い) | 未知の記録形式の扱い | 解決済み | [Q-020](261212-porter-packet-trace-discussion.md#q-020-pcapng-のリンク種別) | LADR-009 |
| [Q-052](261212-porter-packet-trace-discussion.md#q-052-低下率を判定する測定条件) | 低下率を判定する測定条件 | 解決済み | [Q-030](261212-porter-packet-trace-discussion.md#q-030-無効時に許容する低下率) | LADR-010 |
| [Q-053](261212-porter-packet-trace-discussion.md#q-053-性能測定での無効状態) | 性能測定での無効状態 | 解決済み | [Q-030](261212-porter-packet-trace-discussion.md#q-030-無効時に許容する低下率) | LADR-010 |
| [Q-054](261212-porter-packet-trace-discussion.md#q-054-満杯時の記録の優先順位) | 満杯時の記録の優先順位 | 解決済み | [Q-009](261212-porter-packet-trace-discussion.md#q-009-記録領域が満杯のときの扱い)、[Q-048](261212-porter-packet-trace-discussion.md#q-048-未出力の記録に使う既定容量) | LADR-006 |
| [Q-055](261212-porter-packet-trace-discussion.md#q-055-抑制する通信の範囲) | 抑制する通信の範囲 | 解決済み | [Q-048](261212-porter-packet-trace-discussion.md#q-048-未出力の記録に使う既定容量)、[Q-054](261212-porter-packet-trace-discussion.md#q-054-満杯時の記録の優先順位) | LADR-006 |
| [Q-056](261212-porter-packet-trace-discussion.md#q-056-書き出しが進まないときの扱い) | 書き出しが進まないときの扱い | 解決済み | [Q-010](261212-porter-packet-trace-discussion.md#q-010-出力障害時の通信)、[Q-011](261212-porter-packet-trace-discussion.md#q-011-記録の欠落の通知)、[Q-054](261212-porter-packet-trace-discussion.md#q-054-満杯時の記録の優先順位) | LADR-006 |
| [Q-057](261212-porter-packet-trace-discussion.md#q-057-通信中の書き出し待ちの上限) | 通信中の書き出し待ちの上限 | 解決済み | [Q-056](261212-porter-packet-trace-discussion.md#q-056-書き出しが進まないときの扱い) | LADR-006 |
| [Q-058](261212-porter-packet-trace-discussion.md#q-058-正常終了時の待ち時間の起点) | 正常終了時の待ち時間の起点 | 解決済み | [Q-016](261212-porter-packet-trace-discussion.md#q-016-正常終了時の未出力分)、[Q-050](261212-porter-packet-trace-discussion.md#q-050-終了時に書き込みが戻らない場合) | LADR-008 |
| [Q-059](261212-porter-packet-trace-discussion.md#q-059-記録終了の失敗の通知先) | 記録終了の失敗の通知先 | 解決済み | [Q-010](261212-porter-packet-trace-discussion.md#q-010-出力障害時の通信)、[Q-050](261212-porter-packet-trace-discussion.md#q-050-終了時に書き込みが戻らない場合)、[Q-058](261212-porter-packet-trace-discussion.md#q-058-正常終了時の待ち時間の起点) | LADR-008 |
| [Q-060](261212-porter-packet-trace-discussion.md#q-060-送出を抑制する使用率) | 送出を抑制する使用率 | 解決済み | [Q-055](261212-porter-packet-trace-discussion.md#q-055-抑制する通信の範囲) | LADR-006 |
| [Q-061](261212-porter-packet-trace-discussion.md#q-061-送出の抑制を解除する使用率) | 送出の抑制を解除する使用率 | 解決済み | [Q-055](261212-porter-packet-trace-discussion.md#q-055-抑制する通信の範囲)、[Q-060](261212-porter-packet-trace-discussion.md#q-060-送出を抑制する使用率) | LADR-006 |
| [Q-062](261212-porter-packet-trace-discussion.md#q-062-通信中の一秒の計測開始) | 通信中の一秒の計測開始 | 解決済み | [Q-055](261212-porter-packet-trace-discussion.md#q-055-抑制する通信の範囲)、[Q-056](261212-porter-packet-trace-discussion.md#q-056-書き出しが進まないときの扱い)、[Q-057](261212-porter-packet-trace-discussion.md#q-057-通信中の書き出し待ちの上限) | LADR-006 |

版 10 で、最終仕様のレビューで見つかった未定義の点を質問にしました。

Table: 版 10 の質問

| Q-ID | 論点 | 状態 | 依存・関連 | 反映先の決定 |
| --- | --- | --- | --- | --- |
| [Q-063](261212-porter-packet-trace-discussion.md#q-063-相手へ抑制を要求する経路) | 相手へ抑制を要求する経路 | 解決済み | [Q-010](261212-porter-packet-trace-discussion.md#q-010-出力障害時の通信)、[Q-055](261212-porter-packet-trace-discussion.md#q-055-抑制する通信の範囲) | LADR-015 |
| [Q-064](261212-porter-packet-trace-discussion.md#q-064-相手への抑制要求の方式) | 相手への抑制要求の方式 | 解決済み | [Q-055](261212-porter-packet-trace-discussion.md#q-055-抑制する通信の範囲)、[Q-063](261212-porter-packet-trace-discussion.md#q-063-相手へ抑制を要求する経路)、[Q-065](261212-porter-packet-trace-discussion.md#q-065-フロー制御の資源を作る時点) | LADR-015 |
| [Q-065](261212-porter-packet-trace-discussion.md#q-065-フロー制御の資源を作る時点) | フロー制御の資源を作る時点 | 解決済み | [Q-064](261212-porter-packet-trace-discussion.md#q-064-相手への抑制要求の方式)、[Q-021](261212-porter-packet-trace-discussion.md#q-021-性能の受入条件) | LADR-015 |
| [Q-066](261212-porter-packet-trace-discussion.md#q-066-抑制中の送信-api-の振る舞い) | 抑制中の送信 API の振る舞い | 解決済み | [Q-055](261212-porter-packet-trace-discussion.md#q-055-抑制する通信の範囲)、[Q-057](261212-porter-packet-trace-discussion.md#q-057-通信中の書き出し待ちの上限) | LADR-006 |
| [Q-067](261212-porter-packet-trace-discussion.md#q-067-終了処理の開始後の抑制) | 終了処理の開始後の抑制 | 解決済み | [Q-066](261212-porter-packet-trace-discussion.md#q-066-抑制中の送信-api-の振る舞い) | LADR-006 |
| [Q-068](261212-porter-packet-trace-discussion.md#q-068-開く時点で専用ファイルがない場合) | 開く時点で専用ファイルがない場合 | 解決済み | [Q-024](261212-porter-packet-trace-discussion.md#q-024-実行中の設定の読み込み元)、[Q-035](261212-porter-packet-trace-discussion.md#q-035-設定の復旧後の再開) | LADR-013 |
| [Q-069](261212-porter-packet-trace-discussion.md#q-069-開く時点で専用ファイルを解析できない場合) | 開く時点で専用ファイルを解析できない場合 | 解決済み | [Q-010](261212-porter-packet-trace-discussion.md#q-010-出力障害時の通信)、[Q-068](261212-porter-packet-trace-discussion.md#q-068-開く時点で専用ファイルがない場合) | LADR-013 |
| [Q-070](261212-porter-packet-trace-discussion.md#q-070-専用ファイルを設定の検査の対象にするか) | 専用ファイルを設定の検査の対象にするか | 解決済み | [Q-069](261212-porter-packet-trace-discussion.md#q-069-開く時点で専用ファイルを解析できない場合) | LADR-005 |
| [Q-071](261212-porter-packet-trace-discussion.md#q-071-記録が止まった後の再開の条件) | 記録が止まった後の再開の条件 | 解決済み | [Q-035](261212-porter-packet-trace-discussion.md#q-035-設定の復旧後の再開)、[Q-056](261212-porter-packet-trace-discussion.md#q-056-書き出しが進まないときの扱い) | LADR-013 |
| [Q-072](261212-porter-packet-trace-discussion.md#q-072-実行中の無効化での未出力の記録) | 実行中の無効化での未出力の記録 | 解決済み | [Q-071](261212-porter-packet-trace-discussion.md#q-071-記録が止まった後の再開の条件) | LADR-008 |
| [Q-073](261212-porter-packet-trace-discussion.md#q-073-所有者だけが読めるファイルを作る部品) | 所有者だけが読めるファイルを作る部品 | 解決済み | [Q-013](261212-porter-packet-trace-discussion.md#q-013-記録ファイルの保護)、[Q-014](261212-porter-packet-trace-discussion.md#q-014-保存先の閲覧権限)、[Q-074](261212-porter-packet-trace-discussion.md#q-074-実行ユーザーだけが読めることの定義) | LADR-007 |
| [Q-074](261212-porter-packet-trace-discussion.md#q-074-実行ユーザーだけが読めることの定義) | 実行ユーザーだけが読めることの定義 | 解決済み | [Q-014](261212-porter-packet-trace-discussion.md#q-014-保存先の閲覧権限)、[Q-073](261212-porter-packet-trace-discussion.md#q-073-所有者だけが読めるファイルを作る部品) | LADR-007 |
| [Q-075](261212-porter-packet-trace-discussion.md#q-075-性能の受入条件の判定の手順) | 性能の受入条件の判定の手順 | 解決済み | [Q-021](261212-porter-packet-trace-discussion.md#q-021-性能の受入条件)、[Q-076](261212-porter-packet-trace-discussion.md#q-076-性能を測る-os) | LADR-010 |
| [Q-076](261212-porter-packet-trace-discussion.md#q-076-性能を測る-os) | 性能を測る OS | 解決済み | [Q-075](261212-porter-packet-trace-discussion.md#q-075-性能の受入条件の判定の手順) | LADR-010 |
| [Q-077](261212-porter-packet-trace-discussion.md#q-077-cli-での書き換えと-jsonc-のコメント) | CLI での書き換えと JSONC のコメント | 解決済み | [Q-024](261212-porter-packet-trace-discussion.md#q-024-実行中の設定の読み込み元)、[Q-038](261212-porter-packet-trace-discussion.md#q-038-実行中に変更できる項目) | LADR-005 |
| [Q-078](261212-porter-packet-trace-discussion.md#q-078-未出力の記録に使うメモリの上限の変更) | 未出力の記録に使うメモリの上限の変更 | 解決済み | [Q-038](261212-porter-packet-trace-discussion.md#q-038-実行中に変更できる項目) | LADR-005 |
| [Q-079](261212-porter-packet-trace-discussion.md#q-079-送信の失敗の記録) | 送信の失敗の記録 | 解決済み | [Q-019](261212-porter-packet-trace-discussion.md#q-019-分析用の付属物) | LADR-003 |
| [Q-080](261212-porter-packet-trace-discussion.md#q-080-専用ファイル名の大文字と小文字) | 専用ファイル名の大文字と小文字 | 解決済み | [Q-040](261212-porter-packet-trace-discussion.md#q-040-末尾が-jsonc-以外のファイル名) | LADR-005 |
| [Q-081](261212-porter-packet-trace-discussion.md#q-081-抑制の理由を区別するパケットの形式) | 抑制の理由を区別するパケットの形式 | 解決済み | [Q-063](261212-porter-packet-trace-discussion.md#q-063-相手へ抑制を要求する経路)、[Q-064](261212-porter-packet-trace-discussion.md#q-064-相手への抑制要求の方式)、[Q-082](261212-porter-packet-trace-discussion.md#q-082-トレースによる止める状態と積算)、[Q-084](261212-porter-packet-trace-discussion.md#q-084-送出上限を使わない受信側のトレースによる要求) | LADR-015 |
| [Q-082](261212-porter-packet-trace-discussion.md#q-082-トレースによる止める状態と積算) | トレースによる止める状態と積算 | 解決済み | [Q-063](261212-porter-packet-trace-discussion.md#q-063-相手へ抑制を要求する経路)、[Q-081](261212-porter-packet-trace-discussion.md#q-081-抑制の理由を区別するパケットの形式)、[Q-083](261212-porter-packet-trace-discussion.md#q-083-トレースによる抑制で全体が止まる時間) | LADR-015 |
| [Q-083](261212-porter-packet-trace-discussion.md#q-083-トレースによる抑制で全体が止まる時間) | トレースによる抑制で全体が止まる時間 | 解決済み | [Q-011](261212-porter-packet-trace-discussion.md#q-011-記録の欠落の通知)、[Q-056](261212-porter-packet-trace-discussion.md#q-056-書き出しが進まないときの扱い)、[Q-082](261212-porter-packet-trace-discussion.md#q-082-トレースによる止める状態と積算) | LADR-015 |
| [Q-084](261212-porter-packet-trace-discussion.md#q-084-送出上限を使わない受信側のトレースによる要求) | 送出上限を使わない受信側のトレースによる要求 | 解決済み | [Q-064](261212-porter-packet-trace-discussion.md#q-064-相手への抑制要求の方式)、[Q-065](261212-porter-packet-trace-discussion.md#q-065-フロー制御の資源を作る時点)、[Q-081](261212-porter-packet-trace-discussion.md#q-081-抑制の理由を区別するパケットの形式) | LADR-015 |
| [Q-085](261212-porter-packet-trace-discussion.md#q-085-close-での記録の受付終了の位置) | close での記録の受付終了の位置 | 解決済み | [Q-058](261212-porter-packet-trace-discussion.md#q-058-正常終了時の待ち時間の起点)、[Q-067](261212-porter-packet-trace-discussion.md#q-067-終了処理の開始後の抑制) | LADR-008 |
| [Q-086](261212-porter-packet-trace-discussion.md#q-086-期限後も戻らない書き込みとサービスの終了) | 期限後も戻らない書き込みとサービスの終了 | 解決済み | [Q-010](261212-porter-packet-trace-discussion.md#q-010-出力障害時の通信)、[Q-050](261212-porter-packet-trace-discussion.md#q-050-終了時に書き込みが戻らない場合) | LADR-008 |
| [Q-087](261212-porter-packet-trace-discussion.md#q-087-専用ファイルの変更の検出方法) | 専用ファイルの変更の検出方法 | 解決済み | [Q-032](261212-porter-packet-trace-discussion.md#q-032-変更の確認間隔) | LADR-005 |
| [Q-088](261212-porter-packet-trace-discussion.md#q-088-cli-による専用ファイルの書き込み方法) | CLI による専用ファイルの書き込み方法 | 解決済み | [Q-077](261212-porter-packet-trace-discussion.md#q-077-cli-での書き換えと-jsonc-のコメント)、[Q-087](261212-porter-packet-trace-discussion.md#q-087-専用ファイルの変更の検出方法) | LADR-005 |
| [Q-089](261212-porter-packet-trace-discussion.md#q-089-第-6-引数の空文字列と長すぎるパス) | 第 6 引数の空文字列と長すぎるパス | 解決済み | [Q-039](261212-porter-packet-trace-discussion.md#q-039-引数の省略と既存コードの互換性)、[Q-069](261212-porter-packet-trace-discussion.md#q-069-開く時点で専用ファイルを解析できない場合) | LADR-014 |
| [Q-090](261212-porter-packet-trace-discussion.md#q-090-解析ツールでの圧縮と分割の扱い) | 解析ツールでの圧縮と分割の扱い | 解決済み | [Q-007](261212-porter-packet-trace-discussion.md#q-007-記録する位置)、[Q-019](261212-porter-packet-trace-discussion.md#q-019-分析用の付属物) | LADR-009 |
| [Q-091](261212-porter-packet-trace-discussion.md#q-091-監視と書き出しを行うスレッド) | 監視と書き出しを行うスレッド | 解決済み | [Q-010](261212-porter-packet-trace-discussion.md#q-010-出力障害時の通信)、[Q-065](261212-porter-packet-trace-discussion.md#q-065-フロー制御の資源を作る時点) | LADR-005 |
| [Q-092](261212-porter-packet-trace-discussion.md#q-092-解析手段の形) | 解析手段の形 | 解決済み | [Q-019](261212-porter-packet-trace-discussion.md#q-019-分析用の付属物)、[Q-090](261212-porter-packet-trace-discussion.md#q-090-解析ツールでの圧縮と分割の扱い) | LADR-009 |
| [Q-093](261212-porter-packet-trace-discussion.md#q-093-wireshark-の解析器の検証方法) | Wireshark の解析器の検証方法 | 解決済み | [Q-092](261212-porter-packet-trace-discussion.md#q-092-解析手段の形) | LADR-009 |

## 対象成果物と合意版

最終決定事項 (最終仕様) の設計書: `261212-porter-packet-trace-design.md`

検討用 Markdown の合意版 (第 1 ゲート): 版 13

最終仕様 (design.md) の合意版 (第 2 ゲート): 未承認

更新予定の成果物: porter の機能仕様、構成と CLI、公開 API と呼び出し元、送受信処理、記録と解析の部品、テスト、利用者向け文書 (作業 WBS の 4.1 〜 4.10)

無効時は変更前からのスループット低下率が 3% 以下なら合格とし、有効時は測定結果を報告します。以下を受入条件とします。

Table: 通信記録の受入条件と検証方法

| 条件 | 確認方法 |
| --- | --- |
| 公開 API と設定名 | 6 引数で再ビルドし、パスと NULL の両方を検証する。east.json と east.jsonc が同じ専用ファイルを参照することを確認する |
| 容量と世代管理 | 既定の 64 MB と 10 世代、保存先変更前後の振り分け、上限引き下げ後の次の切り替えでの削除を検証する |
| 再送と時刻 | 初回の複数経路送出を再送に含めず、印のある送信を経路別に照合する。UTC とプロセス内の経過時間を読み戻す |
| UDP の一括送信と TCP の分割読み取り | 既知の送受信件数を記録と照合し、二重計上や未完了の送信を成功とする誤りを検出する |
| 再送、複数経路、検証失敗 | 同じ通番を含む試験データで経路と送出を区別し、受信後の破棄と記録の欠落を区別できるか調べる |
| 無効時と各詳細度 | 既知の目印を含む本文で保存範囲を検査する。先頭 N バイトの指定では N の前後と空の本文を試す。鍵や許可していない平文が含まれないことを確認する |
| 再読み込みの失敗 | 1 秒ごとの確認、初回失敗から 5 秒の期限、再失敗時の期限維持、権限拒否時の即時停止、復旧通知と自動再開を確認する |
| 実行中の設定変更 | 記録の開始と停止、詳細度の切り替え、構文エラー、対象外サービスの動作を確認する |
| 送出抑制と解除 | 抑制 (80%) と解除 (50%) のしきい値の直前、一致、直後を試す。満杯に達しないまま出力が止まる場合と、別の理由で抑制が続く場合を確認する |
| 記録領域の満杯 | 既定の 16 MB で低速な出力と出力の停止を分けて再現し、送受信の抑制と解除、制御通信、UDP の受信損失、記録の欠落を別々に確認する |
| 終了時の出力停滞 | 受付終了から合計 1 秒で記録の終了を失敗とし、通信の戻り値と通知に影響せず、既存ログに失敗が残ることを確認する。処理中の資源を解放しないことも確認する |
| 未対応の記録形式 | 対応版の間に未知の版を挟み、読み飛ばした件数と不完全な集計の表示、後続の解析を確認する |
| 出力遅延、容量不足、権限不足、同名ファイル | 通信結果、停止通知、欠落件数、既存ファイルの内容を確認する |
| 正常終了と異常終了 | 未出力件数と終了時間を測り、末尾を切ったファイルで完全な記録と不完全な記録を判別できるか調べる |
| 解析と性能 | Linux と Windows で記録を読み比べる。通信条件と出力先をそろえ、変更前、無効時、各詳細度のスループットと記録の欠落率を併記する |

性能は p1 と p5 のそれぞれでパス未指定と設定監視中の無効状態を測り、4 条件すべてで中央値が変更前の 97% 以上であることを確認します。

## 経緯

Table: 案件の進行記録

| 日時 (JST) | 出来事 | 内容・参照先 |
| --- | --- | --- |
| 2026-12-12 07:21 | 案件の開始 | 全体管理文書、検討用 Markdown (版 1、Q-001 から Q-014)、簡易 ADR (LADR-001) を作成 |
| 2026-12-12 15:50:12 | 検討再開 | ユーザーの依頼により、質問前に 3 文書を見直す |
| 2026-12-12 15:51:34 | ユーザーの補足 | 回答前の質問と選択肢の全面再生成を許可 |
| 2026-12-12 15:53:26 | ユーザーの補足 | 確認前のため、質問番号を含めて全面的に再構成 |
| 2026-12-12 15:55:59 | 版 2 の作成 | 23 問に再構成し、質問一覧と検証案を更新。回答はすべて未記入 |
| 2026-12-12 16:07:09 | 回答受付 | 版 2 の 23 問に対する保存済みの回答を確認 |
| 2026-12-12 16:10:03 | 版 3 の作成 | 23 件の回答を LADR-003 〜 LADR-012 に反映し、7 問を追加 |
| 2026-12-12 16:18:08 | 回答受付 | 追加 7 問の回答を確認 |
| 2026-12-12 16:19:50 | 版 4 の作成 | 6 件を決定事項に反映。再読み込み失敗時の扱いを含む 8 問を追加 |
| 2026-12-12 16:23:11 | 回答受付 | 追加 8 問の回答を確認 |
| 2026-12-12 16:25:11 | 版 5 の作成 | 再読み込みの猶予と復旧条件を LADR-013 に記録。公開 API の互換性など 9 問を追加 |
| 2026-12-12 16:32:17 | 回答受付 | 保存済みの 9 件の回答と補足を確認 |
| 2026-12-12 16:34:13 | 版 6 の作成 | 47 件の判断を解決済みとし、容量、終了時の動作、解析、性能について 6 問を追加 |
| 2026-12-12 16:38:00 | 回答受付 | 6 問の回答と補足を確認 |
| 2026-12-12 16:40:04 | 版 7 の作成 | 満杯時の扱いを再検討し、通信の抑制と終了時の期限について 6 問を追加 |
| 2026-12-12 16:45:30 | 回答受付 | 追加 6 問の回答と補足を確認 |
| 2026-12-12 16:46:52 | 版 8 の作成 | 59 件の回答を反映し、抑制と解除のしきい値、計測開始について 3 問を追加 |
| 2026-12-12 16:49:40 | 回答受付 | しきい値と計測開始の回答 3 件を確認 |
| 2026-12-12 16:50:11 | 版 9 の作成 | 62 件の回答を反映し、しきい値と計測開始を LADR-006 に記録 |
| 2026-12-12 16:50:28 | 第 1 ゲート通過 | 6 観点と全 62 件の回答を簡易 ADR の 14 項目と照合し、版 9 を合意版に確定 |
| 2026-12-12 16:52:03 | 最終仕様作成 | 前提合意版 9 に基づき最終仕様を作成 |
| 2026-12-12 16:52:38 | 第 2 ゲートの承認待ち | 最終仕様と受入条件の照合を完了 |
| 2026-12-12 23:56:41 | 担当の引き継ぎ | ユーザーの指示 (「porter にある通信トレースの案件も引き取って欲しい」) により、codex から WSL の Claude Code (c-mod-main-wsl) へ引き継ぎ。未コミットだった版 9 の文書を記録し、第 2 ゲートの承認待ちから再開 |
| 2026-12-13 00:05:18 | 最終仕様のレビューと差し戻し | ユーザーの問い (「あなたの目でも問題なさそうということですね」) を受け、版 9 の最終仕様を Fable にレビューさせました (読み取りだけ)。承認前に決めるべき点 7 件と、利用者に見える未定義の点が見つかったため、第 2 ゲートの依頼を取り下げ、版 10 の質問 Q-063 から Q-080 を追加しました |
| 2026-12-13 06:47:37 | 版 10 の回答の検証と版 11 の質問作成 | Q-063 から Q-080 の回答 (2026-12-13 06:43:54 JST 保存) を検証し、解決済みにしました。Q-063 で C (プロトコルの版を変え、相手側で積算から除く区別を加える) が選ばれ、Q-064 も同じ趣旨のため、形式と送信側の扱いを版 11 の質問 Q-081 から Q-084 として追加しました。Q-069 の補足の問い (通知先) には、既存の決定 (Q-011、Q-059: 既存ログ) で答えました。決定は LADR-003、005、006、007、008、010、013、015 に反映しました |
| 2026-12-13 07:33:53 | 版 11 の回答の検証と第 1 ゲートの通過 | Q-081 から Q-084 の回答 (2026-12-13 07:33:21 JST 保存、いずれも A) を検証し、解決済みにしました。未解決の Q と観点がないため第 1 ゲートを通過とし、版 11 を合意版として最終仕様の改訂に着手しました。決定は LADR-015 に反映しました |
| 2026-12-13 07:37:32 | 第 1 ゲートの取り消しと版 12 の質問作成 | 最終仕様の改訂の準備で、版 9 のレビュー (Fable) が「実装中に決めてよい」とした点を見直しました。close での受付終了の位置、期限後の書き込みの扱い、解析手段の形など、利用者に見える判断が残っていたため、第 1 ゲートの通過を取り消し、版 12 の質問 Q-085 から Q-092 を追加しました。設計の事実の記載だけで足りる点 (平文がエレメントの列であること、過去の起動のファイルの削除手順、時間の境界の検証に単調時計の mock を使うこと) は最終仕様の改訂で扱います |
| 2026-12-13 07:50:49 | 版 12 の回答の検証と版 13 の質問作成 | Q-085 から Q-092 の回答 (2026-12-13 07:46:40 JST 保存) を検証し、解決済みにしました。Q-087 は B (更新時刻、サイズ、識別子の組)、Q-092 は C (Python と Wireshark の Lua の両方) でした。Lua の解析器の検証方法を版 13 の質問 Q-093 として追加しました。決定は LADR-005、008、009、014 に反映しました |
| 2026-12-13 08:06:05 | 版 13 の回答の検証と第 1 ゲートの通過 | Q-093 の回答 (2026-12-13 08:04:14 JST 保存、A と補足) を検証し、解決済みにしました。未解決の Q と観点がなくなったため第 1 ゲートを通過とし、版 13 を合意版として最終仕様の改訂に着手しました |
| 2026-12-13 08:08:01 | 最終仕様の改訂 | 合意版 13 に基づき最終仕様を改訂しました。プロトコルの版 6 と理由の 1 バイト、cplat の `CPLAT_FILE_OPEN_OWNER_ONLY`、トレースのスレッド、close の受付終了と期限、解析手段 (Python と Lua)、性能の判定の条件を加えました。第 2 ゲートの前に Fable にレビューさせます |
| 2026-12-13 08:15:21 | 改訂した最終仕様のレビュー | Fable のレビュー (`/tmp/claude-1000/s/658234947632/scratchpad/fable-trace2/review.md`、セッションの一時ファイル) で、A 5 件、B 11 件、C 11 件の指摘を受けました。既存の送出上限による停止と状態 5 との相互作用が未定義のため、第 2 ゲートを依頼せず、版 14 の質問を作成します |

## 反映と検証の記録

前提合意版 9 と最終仕様の受入条件を照合しました。全 62 件の選択、評価、決定事項との対応、4 文書のリンクと Markdown の整形を確認しました。実装と動作検証は未着手です。
