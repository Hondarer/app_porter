<!--
生成元: agree-before-implement スキル
文書種別: 全体管理文書 (overview)
最終更新日時: 2026-12-25 03:08:52 JST
最終更新エージェント: claude code / セッション ID: session_01KJc53T1R1GDcwNHSVt5a4a
稼働 OS: Linux (WSL)
上流文書: 261214-porter-send-rate-limit-backlog.md (BL-001)、261214-porter-send-rate-limit-advisory.md
下流文書: 261216-porter-send-rate-limit-discussion.md、261216-porter-send-rate-limit-lightadr.md、261216-porter-send-rate-limit-design.md、261216-porter-send-rate-limit-backlog.md (未作成・削除あり)
再開手順: 作業前に agree-before-implement スキル (SKILL.md) を読み込んでください (正規のスキル配置先に見つからない場合は、ワークスペースや環境内のパスから探索してください)。この文書と最新の検討用 Markdown、対象成果物の実態を照合し、作業 WBS の ← **CURRENT** (並行待機時は 🔁️) から再開します。
-->

# 261216 porter の送信帯域制限 全体管理

## 案件の識別

検討 ID: 261216-porter-send-rate-limit

検討用 Markdown の版: 6

状態: 作業中

## 作業 WBS と進捗管理

凡例: ⏸️ 未着手、🔁️ 実施中、🚫 ブロック中、⚠️ 要注意、✅ 完了。現在取り組んでいる末端項目の末尾に `← **CURRENT**` を付けます。

- 🔁️ 0. 対策元の残課題一覧の更新
    - ✅ 0.1. 対策元 ([BL-001](261214-porter-send-rate-limit-backlog.md#bl-001-一定時間内の送信量を制限する方法を決める)) の状態を「検討中」にし、継続案件を記録
    - ✅ 0.2. 最終仕様の作成時に、確定方針と状態「対応中」を記録
    - ⏸️ 0.3. 実装と検証の完了時に、状態「対応済み」と対処内容を記録
- ✅ 1. 検討用 Markdown のための情報収集と質問の実施
    - ✅ 1.1. 前提条件と要求事項の調査 (アドバイザリの記載を porter 2fb2818 の送信経路と照合)
    - ✅ 1.2. 課題・論点の抽出と確認項目 ([Q-001](261216-porter-send-rate-limit-discussion.md#q-001-送信量の制限を-porter-に組み込むか) から [Q-010](261216-porter-send-rate-limit-discussion.md#q-010-着手の時期)) の作成
    - ✅ 1.3. ユーザー回答の受付と記録 (版 1)
    - ✅ 1.4. 回答検証、簡易 ADR (lightadr.md) 反映 (LADR-001 から LADR-010)、WBS 見直し
    - ✅ 1.5. 版 2 の確認項目 ([Q-011](261216-porter-send-rate-limit-discussion.md#q-011-raw-モードのサービスに書いた設定の扱い) から [Q-018](261216-porter-send-rate-limit-discussion.md#q-018-制限で待ったことを確かめる手段)) の作成
    - ✅ 1.6. ユーザー回答の受付と記録 (版 2)
    - ✅ 1.7. 回答検証、簡易 ADR 反映 (LADR-011 から LADR-018)、WBS 見直し (版 2)
    - ✅ 1.8. 版 3 の確認項目 ([Q-019](261216-porter-send-rate-limit-discussion.md#q-019-nack-に応える再送の-data-の待ち方)) の作成
    - ✅ 1.9. ユーザー回答の受付と記録 (版 3)
    - ✅ 1.10. 回答検証、簡易 ADR 反映 (LADR-019)、WBS 見直し (版 3)
    - ✅ 1.11. 版 4 の確認項目 ([Q-020](261216-porter-send-rate-limit-discussion.md#q-020-速度の-0-と既存の-0-と--1-の規則の食い違い)) の作成 (最終仕様の作成中に、Q-013 の決定と既存の 0 と -1 の規則の食い違いを発見)
    - ✅ 1.12. ユーザー回答の受付と記録 (版 4)
    - ✅ 1.13. 回答検証、簡易 ADR 反映 (LADR-013 の更新)、WBS 見直し (版 4)
- ✅ 2. 前提合意と残懸念の解消 (第 1 ゲート: 自動通過) (版 3 の通過は Q-020 の追加で取り消し、版 4 で通過)
    - ✅ 2.1. 全論点の未解決事項・質問の解消確認
    - ✅ 2.2. 方針確定・簡易 ADR 一致確認・合意版記録
- ✅ 3. 最終仕様 (design.md) の作成と承認の受付 (第 2 ゲート)
    - ✅ 3.1. 最終仕様 (261216-porter-send-rate-limit-design.md) の作成
    - ✅ 3.2. 受入条件と整合性の確認
    - ✅ 3.3. 最終仕様の承認の受付 (第 2 ゲート)
    - ✅ 3.4. 再編成の後のソースと Q-021 から Q-024 の回答に合わせた、最終仕様の改訂部分の承認の受付
- 🔁️ 4. 承認された最終仕様に従った作業の実施 (LADR-010 のとおり、通信記録の案件とファイルが重ならない時点から着手)
    - ⚠️ 4.1. 機能仕様 (docs/functional-spec/transport.md、delivery.md) の適用範囲と要件の改訂 (実装が文書どおりであることは、4.4 から 4.6 で確かめる) (Linux で成功。未確認: Windows。確認方法: この版を含む CI の結果を見る)
    - ⚠️ 4.2. 公開の構造体と定数 (porter_type.h、porter_const.h) と docs/api.md (Linux で成功。未確認: Windows。確認方法: この版を含む CI の結果を見る)
    - ⚠️ 4.3. 設定の読み込みと検査、設定の確認の出力、docs/config.md (Linux で成功。未確認: Windows。確認方法: この版を含む CI の結果を見る)
    - 🔁️ 4.4. 残量の管理と新規の DATA の待ち (送信スレッド、ソケット入出力)
    - ⚠️ 4.5. 再送の送信スレッドへの受け渡し (受信ウィンドウ、送信スレッド) (Linux で成功。未確認: Windows。確認方法: この版を含む CI の結果を見る)
    - ⏸️ 4.6. 制御パケットの差し引き (疎通確認、フロー制御、終了処理、鍵交換など) と終了処理での待ち
    - ⏸️ 4.7. 単体テストと結合テストの追加
    - ⏸️ 4.8. 構造の文書 (docs/architecture.md、docs/sequence-data.md) とコード コメントへの永続的知見の反映
    - ⏸️ 4.9. 局所テストおよび機械的検証の実施 (Windows での確認を含む)
    - ⏸️ 4.10. 受入条件への適合確認
    - ⏸️ 4.11. 簡易 ADR (lightadr.md) の最終確認
    - ⏸️ 4.12. 残課題一覧 (backlog.md) の再構築と整理
- ⏸️ 5. 成果物の承認の受付 (第 3 ゲート)
    - ⏸️ 5.1. 成果物・検証結果・残課題の提示
    - ⏸️ 5.2. 成果物の承認の受付 (第 3 ゲート・終了処理)

## 対象と参照資料

対象成果物: porter の機能仕様 (通信方式、配送、サービス管理)、設定仕様、設定の読み込みと検査、送信経路 (送信スレッド、ソケット入出力、制御パケットの送信経路)、テスト ([LADR-001](261216-porter-send-rate-limit-lightadr.md#ladr-001-送信量の制限を-porter-に組み込む))

今回の対象範囲: 一定時間内の送信量の制限 (対策元 BL-001)。受信側の処理能力に応じた既存のフロー制御の変更は対象外。

書き込み可能な検討文書: この文書、検討用 Markdown (261216-porter-send-rate-limit-discussion.md)、簡易 ADR (261216-porter-send-rate-limit-lightadr.md)、残課題一覧 (261216-porter-send-rate-limit-backlog.md、必要時)、対策元の残課題一覧 (261214-porter-send-rate-limit-backlog.md)

参照資料と版:

- 対策元の残課題一覧とアドバイザリ (porter 0bd25b3 時点の調査、2026-12-14)
- porter 2fb2818 の [通信方式の機能仕様](../../functional-spec/transport.md)、[配送の機能仕様](../../functional-spec/delivery.md)、[設定仕様](../../config.md)、[送信スレッド](../../../prod/libsrc/porter/thread/potr_send_thread.c)、[送信要求の受付](../../../prod/libsrc/porter/api/potr_service_send.c)

## 観点別の確認

| 観点 | 状態 | 根拠・関連 Q |
| --- | --- | --- |
| 目的・利用者 | 確認済み | [LADR-001](261216-porter-send-rate-limit-lightadr.md#ladr-001-送信量の制限を-porter-に組み込む)、[LADR-002](261216-porter-send-rate-limit-lightadr.md#ladr-002-制限の方式はトークン-バケットとする) |
| 範囲・境界 | 確認済み | [LADR-006](261216-porter-send-rate-limit-lightadr.md#ladr-006-サービスごとに全経路と全相手の合計を制限する)、[LADR-007](261216-porter-send-rate-limit-lightadr.md#ladr-007-raw-モード以外の通信種別に適用する)、[LADR-011](261216-porter-send-rate-limit-lightadr.md#ladr-011-raw-モードのサービスに書いた設定は設定エラーとする) |
| 入力・根拠 | 確認済み | [LADR-003](261216-porter-send-rate-limit-lightadr.md#ladr-003-ソケットへ渡す長さを数える)、[LADR-005](261216-porter-send-rate-limit-lightadr.md#ladr-005-設定は-send_rate_limit-と-send_burst_size-とする)、[LADR-008](261216-porter-send-rate-limit-lightadr.md#ladr-008-global-とサービスの両方に置き未指定なら制限しない)、[LADR-013](261216-porter-send-rate-limit-lightadr.md#ladr-013-サービスの--1-で制限を外し-0-は-global-の値を使う)、[LADR-014](261216-porter-send-rate-limit-lightadr.md#ladr-014-速度は-64-ビットの整数で上限-1-tbps-とする)、[LADR-017](261216-porter-send-rate-limit-lightadr.md#ladr-017-速度だけが決まり集中許容量が決まらなければ設定エラーとする) |
| 整合性・依存関係 | 確認済み | [LADR-009](261216-porter-send-rate-limit-lightadr.md#ladr-009-送信スレッドで送出を遅らせ戻り値は従来どおりとする)、[LADR-010](261216-porter-send-rate-limit-lightadr.md#ladr-010-実装は通信記録の案件の完了後に着手する) |
| 実現性・例外 | 確認済み | [LADR-004](261216-porter-send-rate-limit-lightadr.md#ladr-004-制御パケットは数えるが待たせない)、[LADR-012](261216-porter-send-rate-limit-lightadr.md#ladr-012-集中許容量が最大パケット長より小さければ設定エラーとする)、[LADR-015](261216-porter-send-rate-limit-lightadr.md#ladr-015-開いた直後は送ってよい量を満杯から始める)、[LADR-016](261216-porter-send-rate-limit-lightadr.md#ladr-016-udp-の終了処理でも制限を守ってすべて送出する)、[LADR-019](261216-porter-send-rate-limit-lightadr.md#ladr-019-nack-に応える再送は送信スレッドが先に送る) |
| 受入条件・検証 | 確認済み | 各決定 (LADR-001 から LADR-018) を単体テストと結合テストで確かめ、Linux と Windows の両方で成功することを受入条件とする。[LADR-018](261216-porter-send-rate-limit-lightadr.md#ladr-018-制限で待ったことを既存のログに-verbose-で出力する) のログで待機を確かめる |
| [Q-019](261216-porter-send-rate-limit-discussion.md#q-019-nack-に応える再送の-data-の待ち方) | NACK に応える再送の DATA の待ち方 | 解決済み | Q-003、Q-004 | [LADR-019](261216-porter-send-rate-limit-lightadr.md#ladr-019-nack-に応える再送は送信スレッドが先に送る) |
| [Q-020](261216-porter-send-rate-limit-discussion.md#q-020-速度の-0-と既存の-0-と--1-の規則の食い違い) | 速度の 0 と既存の 0 と -1 の規則の食い違い | 解決済み | Q-013、Q-017 | [LADR-013](261216-porter-send-rate-limit-lightadr.md#ladr-013-サービスの--1-で制限を外し-0-は-global-の値を使う) |
| [Q-021](261216-porter-send-rate-limit-discussion.md#q-021-複数の経路を使う場合の集中許容量の下限) | 複数の経路を使う場合の集中許容量の下限 | 解決済み | なし | LADR-012 |
| [Q-022](261216-porter-send-rate-limit-discussion.md#q-022-上限を設定しないサービスの再送を送るスレッド) | 上限を設定しないサービスの再送を送るスレッド | 解決済み | なし | LADR-019 |
| [Q-023](261216-porter-send-rate-limit-discussion.md#q-023-設定の確認のコマンドでの実効値の表示) | 設定の確認のコマンドでの実効値の表示 | 解決済み | なし | LADR-020 |
| [Q-024](261216-porter-send-rate-limit-discussion.md#q-024-上限で送信キューが満杯のときの遅い相手の切断) | 上限で送信キューが満杯のときの遅い相手の切断 | 解決済み | なし | LADR-021 |

## 質問一覧

| Q-ID | 論点 | 状態 | 依存・関連 | 反映先の決定 |
| --- | --- | --- | --- | --- |
| [Q-001](261216-porter-send-rate-limit-discussion.md#q-001-送信量の制限を-porter-に組み込むか) | 送信量の制限を porter に組み込むか | 解決済み | なし | [LADR-001](261216-porter-send-rate-limit-lightadr.md#ladr-001-送信量の制限を-porter-に組み込む) |
| [Q-002](261216-porter-send-rate-limit-discussion.md#q-002-上限の意味と制限の方式) | 上限の意味と制限の方式 | 解決済み | Q-001 | [LADR-002](261216-porter-send-rate-limit-lightadr.md#ladr-002-制限の方式はトークン-バケットとする) |
| [Q-003](261216-porter-send-rate-limit-discussion.md#q-003-数える量) | 数える量 | 解決済み | Q-001 | [LADR-003](261216-porter-send-rate-limit-lightadr.md#ladr-003-ソケットへ渡す長さを数える) |
| [Q-004](261216-porter-send-rate-limit-discussion.md#q-004-制御パケットの扱い) | 制御パケットの扱い | 解決済み | Q-002、Q-003 | [LADR-004](261216-porter-send-rate-limit-lightadr.md#ladr-004-制御パケットは数えるが待たせない) |
| [Q-005](261216-porter-send-rate-limit-discussion.md#q-005-設定の単位と名前) | 設定の単位と名前 | 解決済み | Q-002 | [LADR-005](261216-porter-send-rate-limit-lightadr.md#ladr-005-設定は-send_rate_limit-と-send_burst_size-とする) |
| [Q-006](261216-porter-send-rate-limit-discussion.md#q-006-集計する範囲) | 集計する範囲 | 解決済み | Q-001 | [LADR-006](261216-porter-send-rate-limit-lightadr.md#ladr-006-サービスごとに全経路と全相手の合計を制限する) |
| [Q-007](261216-porter-send-rate-limit-discussion.md#q-007-対象の通信種別) | 対象の通信種別 | 解決済み | Q-001 | [LADR-007](261216-porter-send-rate-limit-lightadr.md#ladr-007-raw-モード以外の通信種別に適用する) |
| [Q-008](261216-porter-send-rate-limit-discussion.md#q-008-設定の置き場所と既定値) | 設定の置き場所と既定値 | 解決済み | Q-005 | [LADR-008](261216-porter-send-rate-limit-lightadr.md#ladr-008-global-とサービスの両方に置き未指定なら制限しない) |
| [Q-009](261216-porter-send-rate-limit-discussion.md#q-009-上限を超えたときの呼び出し元への見え方) | 上限を超えたときの呼び出し元への見え方 | 解決済み | Q-007 | [LADR-009](261216-porter-send-rate-limit-lightadr.md#ladr-009-送信スレッドで送出を遅らせ戻り値は従来どおりとする) |
| [Q-010](261216-porter-send-rate-limit-discussion.md#q-010-着手の時期) | 着手の時期 | 解決済み | 261212-porter-packet-trace | [LADR-010](261216-porter-send-rate-limit-lightadr.md#ladr-010-実装は通信記録の案件の完了後に着手する) |
| [Q-011](261216-porter-send-rate-limit-discussion.md#q-011-raw-モードのサービスに書いた設定の扱い) | RAW モードのサービスに書いた設定の扱い | 解決済み | Q-007 | [LADR-011](261216-porter-send-rate-limit-lightadr.md#ladr-011-raw-モードのサービスに書いた設定は設定エラーとする) |
| [Q-012](261216-porter-send-rate-limit-discussion.md#q-012-集中許容量が最大パケット長より小さい場合) | 集中許容量が最大パケット長より小さい場合 | 解決済み | Q-005 | [LADR-012](261216-porter-send-rate-limit-lightadr.md#ladr-012-集中許容量が最大パケット長より小さければ設定エラーとする) |
| [Q-013](261216-porter-send-rate-limit-discussion.md#q-013-速度に-0-を書いた場合) | 速度に 0 を書いた場合 | 解決済み | Q-008 | [LADR-013](261216-porter-send-rate-limit-lightadr.md#ladr-013-サービスの--1-で制限を外し-0-は-global-の値を使う) |
| [Q-014](261216-porter-send-rate-limit-discussion.md#q-014-速度の上限値) | 速度の上限値 | 解決済み | Q-005 | [LADR-014](261216-porter-send-rate-limit-lightadr.md#ladr-014-速度は-64-ビットの整数で上限-1-tbps-とする) |
| [Q-015](261216-porter-send-rate-limit-discussion.md#q-015-開いた直後の送ってよい量) | 開いた直後の送ってよい量 | 解決済み | Q-002 | [LADR-015](261216-porter-send-rate-limit-lightadr.md#ladr-015-開いた直後は送ってよい量を満杯から始める) |
| [Q-016](261216-porter-send-rate-limit-discussion.md#q-016-udp-の終了処理での送信待ちの送出) | UDP の終了処理での送信待ちの送出 | 解決済み | Q-009 | [LADR-016](261216-porter-send-rate-limit-lightadr.md#ladr-016-udp-の終了処理でも制限を守ってすべて送出する) |
| [Q-017](261216-porter-send-rate-limit-discussion.md#q-017-速度と集中許容量の片方だけが決まる場合) | 速度と集中許容量の片方だけが決まる場合 | 解決済み | Q-008 | [LADR-017](261216-porter-send-rate-limit-lightadr.md#ladr-017-速度だけが決まり集中許容量が決まらなければ設定エラーとする) |
| [Q-018](261216-porter-send-rate-limit-discussion.md#q-018-制限で待ったことを確かめる手段) | 制限で待ったことを確かめる手段 | 解決済み | Q-009 | [LADR-018](261216-porter-send-rate-limit-lightadr.md#ladr-018-制限で待ったことを既存のログに-verbose-で出力する) |

## 対象成果物と合意版

最終仕様の設計書: [261216-porter-send-rate-limit-design.md](261216-porter-send-rate-limit-design.md)

検討用 Markdown の合意版 (第 1 ゲート): 版 4 (2026-12-16 12:40、全 20 問が解決済み、6 観点が確認済み、LADR-001 から LADR-019 が各 Q の最終回答と一致)

最終仕様の合意版 (第 2 ゲート): 2026-12-16 12:41 承認 (ユーザーの「送信帯域制限の最終仕様を承認します。」)

更新予定の成果物: 最終仕様の「対象成果物と反映計画」の表のとおり

受入条件: 最終仕様の「受入条件」の表のとおり

## 経緯

| 日時 (JST) | 出来事 | 内容・参照先 |
| --- | --- | --- |
| 2026-12-16 12:12 | 案件の開始 | 対策元 BL-001 から継続案件として開始。全体管理文書と検討用 Markdown (版 1、Q-001 から Q-010) を作成 |
| 2026-12-16 12:19 | 版 1 の回答の受領 | Q-001 から Q-010 に回答 (Q-007 は RAW モードを除く補足付き) |
| 2026-12-16 12:23 | 版 2 の質問の提示 | Q-001 から Q-010 を解決済みにし、簡易 ADR (LADR-001 から LADR-010) を作成。Q-011 から Q-018 を追記 |
| 2026-12-16 12:32 | 版 2 の回答の受領と版 3 の質問 | Q-011 から Q-018 はすべて推奨案 A (補足なし)。簡易 ADR に LADR-011 から LADR-018 を追加。第 1 ゲートの確認で、受信スレッドが行う再送の待ち方が未決定と分かり、Q-019 を追記 |
| 2026-12-16 12:35 | 版 3 の回答の受領と第 1 ゲートの通過 | Q-019 は推奨案 A (補足なし)。LADR-019 を追加。全 Q の解決、6 観点の確認、簡易 ADR と回答の一致を確かめて第 1 ゲートを通過し、最終仕様の作成に着手 |
| 2026-12-16 12:36 | 第 1 ゲートの通過の取り消しと版 4 の質問 | 最終仕様の作成のために設定の読み込みを確かめ、Q-013 の決定 (速度の 0 は制限しない) が、既存のサービスの数値項目の規則 (0 は global の値を使用、-1 は無効) と公開の構造体の規則に食い違うことを発見。Q-013 の作成時に既存の規則を示していなかったため、第 1 ゲートの通過を取り消し、Q-020 を追記 |
| 2026-12-16 12:40 | 版 4 の回答の受領、第 1 ゲートの通過、最終仕様の作成 | Q-020 は推奨案 A (補足なし) で LADR-013 を更新。第 1 ゲートを通過し、最終仕様を作成して承認を依頼。対策元 BL-001 を「対応中」に更新 |
| 2026-12-16 12:41 | 第 2 ゲートの承認 | ユーザーが「送信帯域制限の最終仕様を承認します。」と回答。実装 (4.1 以降) は通信記録の案件 261212-porter-packet-trace の完了後に着手 |
| 2026-12-24 19:08 | 着手の時期の変更 | 通信記録の案件の [Q-148](261212-porter-packet-trace-discussion.md#q-148-待っている-2-つの案件の着手の時期) の回答 (A) により、通信記録の案件の完了を待たずに、変更するファイルが重ならない時点から始める。LADR-010 を改めた。最終仕様に再編成の前の値が残っているため、先に実装の計画と、最終仕様の改訂の案を作る |
| 2026-12-24 19:25 | 実装の計画と検討用 Markdown の版 5 | 再編成の後のソースと最終仕様の違いを調べ、実装の計画と、最終仕様の改訂の案を作った。1 パケットの最大長は、既定値で 1,472 バイトに変わる。UDP のサービスを閉じるときに、残りを送り終える前に疎通確認を止めるいまの順序では、送り終えるまでの時間が長いと、相手が切断と判定することが分かった。この順序を変える。最終仕様から決まらない 4 点を、Q-021 から Q-024 で確認する。回答の後に最終仕様を改訂し、承認を求める。送信の処理の実装は、通信記録の案件の結合テストの後に始める |
| 2026-12-24 20:05 | 版 5 の回答の確認、最終仕様の改訂と検討用 Markdown の版 6 | Q-021、Q-022、Q-024 は A、Q-023 は B。補足はなかった。LADR-012、LADR-016、LADR-019 を改め、LADR-020 と LADR-021 を加えた。最終仕様に、回答、再編成の後の値、決定から決まる細目を反映した。未回答の質問はない。改訂部分の承認を求める |
| 2026-12-24 21:07 | 版 6 の改訂部分の承認と実装の着手 | ユーザーが「送信の速さの制限の最終仕様を承認します」と回答し、最終仕様の改訂部分が承認された。通信記録の案件とファイルが重ならない、残量の計算の部品と、送信キューと送信ウィンドウの追加から、Opus 5.6 xhigh に依頼した。設定を受け付けてから、すべての種別で上限が効くまでの間は、porter のリリースのタグを作らない |
| 2026-12-24 21:39 | 残量の計算の部品、送信キュー、設定の実装の受領 | 残量の計算の部品、送信キューと送信ウィンドウの追加、機能仕様と設定と `porter-config-check` の表示のコードとテストを受け取った。構文と規範の検査だけを終え、ビルドとテストはこれから行う。送信キューと設定は、porter のほぼ全部が作り直しになるため、通信記録の案件の結合テストの後に、まとめて作業ツリーに入れる。実装の細目として、サービスを通知する時期は公開ヘッダーの契約 (本文の検査の前) を保ち、単調時刻を取得できない場合は、送信の処理のほかの箇所と同じくサービスを異常終了とする |
| 2026-12-24 23:50 | 部品、送信キュー、設定の確認と、量の計算の部品のコミット | 複製で、製品全体のビルドと 21 ディレクトリの 1,029 件が成功し、内容のある `.warn` はない。処理を 1 か所ずつ外す 66 件の確認で、すべてテストが失敗した (担当の報告)。途中で、サービスを通知する前に本文全体を 2 回解析し、鍵の導出も 2 回動く誤りが見つかり、必要な項目だけを読むように直した。送ってよい量の計算の部品だけを先にコミットした (59f5264)。まだどこからも使わない。送信キューと設定は、通信記録の案件の結合テストの後に入れる。Windows では確かめていない |
| 2026-12-25 00:42 | 送信キューと設定の適用の着手 | 通信記録の案件の結合テストが入ったため (porter b046547)、送信キューと送信ウィンドウの追加と、設定の実装を作業ツリーに入れ、再送の受け渡しと送信の制限の実装へ進む |
| 2026-12-25 01:35 | 送信キューと設定のコミット | 再送する通番を送信スレッドへ渡すための、送信ウィンドウの印と送信キューの通知を加えた (dd1e0a2)。`send_rate_limit` と `send_burst_size` の読み取りと検査、`porter-config-check` の表示、公開の型、文書と機能仕様を加えた (f3c47c1)。23 ディレクトリの 1,196 件が成功し、内容のある `.warn` はない。担当が、処理を外す 66 通りの確認のすべてで、テストが失敗することを確かめた。差分は自分で読み、最終仕様のとおりであることを確かめた。**設定は受け付けるが、送信の速さはまだ制限しない**。R8 までの間、porter のタグを付けない |
| 2026-12-25 03:08 | 再送を送信スレッドから送る処理 | 受信スレッドは送信ウィンドウに印を付けて渡すだけにし、送信スレッドが新しい DATA より先に、古い通番から再送する (f5f4fa1)。フロー制御と通信記録による抑制の間も再送する。相手が新しいセッションで始まった場合に、渡したまま送っていない再送を取り消す処理を加え、最終仕様に 1 文を足した (取り消さないと、新しい相手が古い通番から受信を始めるため。以前は受けた時点で再送していたので起きなかった)。21 ディレクトリの 1,408 件が成功し、内容のある `.warn` はない。担当が、処理を外す 39 通りの確認のすべてで、テストが失敗することを確かめた。`porterCancelFailureTest` は複製の構成では集計が失敗するため、CI で確かめる。差分は自分で読んだ |

## 反映と検証の記録

未着手。作業後の対応箇所、検証結果、未完了項目を記録します。
