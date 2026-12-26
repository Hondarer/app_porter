<!--
生成元: agree-before-implement スキル
文書種別: 全体管理文書 (overview)
最終更新日時: 2026-12-26 15:31:30 JST
最終更新エージェント: claude code / セッション ID: session_01KJc53T1R1GDcwNHSVt5a4a
稼働 OS: Linux (WSL)
上流文書: `261218-porter-service-reorganization-advisory.md`、`261218-porter-service-reorganization-backlog.md`
下流文書: `261219-porter-service-reorganization-discussion.md`、`261219-porter-service-reorganization-lightadr.md`、`261219-porter-service-reorganization-design.md`、`261219-porter-service-reorganization-backlog.md` (未作成・削除あり)
再開手順: 作業前に agree-before-implement スキル (`SKILL.md`) を読み込んでください (正規のスキル配置先に見つからない場合は、ワークスペースや環境内のパスから探索してください)。この文書と最新の検討用 Markdown、対象成果物の実態を照合し、作業 WBS の `← **CURRENT**` (並行待機時は `🔁️`) から再開します。
-->

# 261219 porter サービス再編成 全体管理

## 案件の識別

検討 ID: 261219-porter-service-reorganization

検討用 Markdown の版: 71

状態: 完了

## 作業 WBS と進捗管理

凡例: ⏸️ 未着手、🔁️ 実施中、🚫 ブロック中、⚠️ 要注意、✅ 完了。現在取り組んでいる末端項目の末尾に `← **CURRENT**` を付けます。

- ✅ 1. 検討用 Markdown のための情報収集と質問の実施
    - ✅ 1.1. 前提条件と要求事項の調査 (事前検討の `261218-porter-service-reorganization-advisory.md` と `-backlog.md` を、Fable のサブエージェントがソースと照合して詳細化。porter 25ca0f8)
    - ✅ 1.2. 課題・論点の抽出と確認項目 (版 1 の [Q-001](261219-porter-service-reorganization-discussion.md#q-001-リポジトリの外の利用者の有無) から [Q-039](261219-porter-service-reorganization-discussion.md#q-039-受け入れ条件の出どころ)) の作成 (Fable のサブエージェントに委譲)
    - ✅ 1.3. ユーザー回答の受付と記録 (版 1。Q-001 から Q-020 の回答を受領)
    - ✅ 1.4. 回答検証、簡易 ADR (`lightadr.md`) 反映、WBS 見直し (版 2。Q-019 の CIDR の提案を受けて [Q-040](261219-porter-service-reorganization-discussion.md#q-040-cidr-を書いたメンバーの意味) から [Q-046](261219-porter-service-reorganization-discussion.md#q-046-マルチキャストとブロードキャストの-group-の名簿の中身) を追加)
    - ✅ 1.5. ユーザー回答の受付と記録 (版 2。Q-040 と Q-041 の回答を受領)
    - ✅ 1.6. 回答検証、簡易 ADR 反映、WBS 見直し (版 3。Q-040 の B を受けて Q-042 と Q-043 を取り下げ、[Q-047](261219-porter-service-reorganization-discussion.md#q-047-範囲で書いたメンバーの-id-の書き方) から [Q-051](261219-porter-service-reorganization-discussion.md#q-051-まだ受信していない範囲のメンバーへの個別送信) を追加)
    - ✅ 1.7. ユーザー回答の受付と記録 (版 3。Q-021 から Q-023、Q-025、Q-026 の回答を受領)
    - ✅ 1.8. 回答検証、簡易 ADR 反映、WBS 見直し (版 4。Q-023 の補足を受けて [Q-052](261219-porter-service-reorganization-discussion.md#q-052-サイジングの案内を書く文書) を追加)
    - ✅ 1.9. ユーザー回答の受付と記録 (版 4。Q-027、Q-029 から Q-039、Q-044 の回答を受領)
    - ✅ 1.10. 回答検証、簡易 ADR 反映、WBS 見直し (版 5。LADR-009 から LADR-011 を作成し、LADR-005 を更新。Q-033 の回答を受けて設計前の確認を 1.11 から 1.13 に展開)
    - ✅ 1.11. 設計前の確認のうち読解 (U-08 証明書方式、U-09 と U-14 相手ごとの死活監視と経路、U-13 機能仕様の見直し箇所) (codex に委譲。`--dangerously-bypass-approvals-and-sandbox` で起動)。結果は `261218-porter-service-reorganization-backlog.md` の BL-001、BL-004、BL-007 の「着手前の調査」に記録
    - ✅ 1.12. 設計前の確認のうち両 OS のソケットの動作 (U-02 から U-05) の検証プログラムと WSL での実行 (codex に委譲。`--dangerously-bypass-approvals-and-sandbox` で起動)。WSL と Windows の結果は BL-003 と BL-008 の「着手前の調査」に記録
    - ✅ 1.13. 設計前の確認のうち試験記録の再実行 (U-01) (codex に委譲。`--dangerously-bypass-approvals-and-sandbox` で起動)。結果は BL-002 の「着手前の調査」に記録
    - ✅ 1.14. ユーザー回答の受付と記録 (版 5。Q-045 から Q-047 の回答を受領)
    - ✅ 1.15. 回答検証、簡易 ADR 反映、WBS 見直し (版 6。Q-047 の補足による方針の転換を受けて Q-048 から Q-051 を取り下げ、[Q-053](261219-porter-service-reorganization-discussion.md#q-053-範囲で書いたメンバーの-id-とピアの区別の方法の転換) から [Q-058](261219-porter-service-reorganization-discussion.md#q-058-まだ受信していない端局と範囲への全員送信) を追加)
    - ✅ 1.16. ユーザー回答の受付と記録 (版 6。Q-053 と Q-054 の回答を受領)
    - ✅ 1.17. 回答検証、簡易 ADR 反映、WBS 見直し (版 7。Q-053 の A を受けて Q-019 と Q-047 を解決済みにし、Q-054 の補足を受けて [Q-060](261219-porter-service-reorganization-discussion.md#q-060-送信先を指定するための-peer_id-の引き方) と [Q-061](261219-porter-service-reorganization-discussion.md#q-061-まだ受信していない範囲の端局のアドレスを指定した場合) を追加)
    - ✅ 1.18. ユーザー回答の受付と記録 (版 7。回答の受領なし。対話で、ブロードキャストの GROUP の相手を匿名ととらえているとのご意見を受領)
    - ✅ 1.19. 対話のご意見の検証と WBS 見直し (版 8。Q-053 の転換で Q-017 の照合が成り立たなくなる点を [Q-062](261219-porter-service-reorganization-discussion.md#q-062-範囲のメンバーに自局が含まれる場合の自局から戻ったデータの照合) で、匿名の扱いを [Q-063](261219-porter-service-reorganization-discussion.md#q-063-共通宛先の-group-で送信者を利用側に区別して見せるか) で確認)
    - ✅ 1.20. ユーザー回答の受付と記録 (版 8。Q-062 と Q-063 の回答を受領)
    - ✅ 1.21. 回答の検証と簡易 ADR 反映 (版 9。Q-063 を解決して LADR-008 に反映。Q-062 は選択と補足の向きが異なるため未解決とし、[Q-064](261219-porter-service-reorganization-discussion.md#q-064-自局から戻ったデータの照合の鍵の確定) を追加)
    - ✅ 1.22. ユーザー回答の受付と記録 (版 9。Q-064 の回答を受領)
    - ✅ 1.23. 回答の検証と簡易 ADR 反映 (版 10。Q-064 と Q-062 を解決して LADR-006 に反映)
    - ✅ 1.24. ユーザー回答の受付と記録 (版 10。Q-024、Q-028、Q-052、Q-055 から Q-057 の回答を受領)
    - ✅ 1.25. 回答の検証と簡易 ADR 反映 (版 11。Q-028、Q-052、Q-055、Q-056、Q-057 を解決して LADR-005、LADR-008、LADR-012 に反映。Q-024 は未解決とし、Q-065 から Q-067 を追加。Q-057 の読み替えから Q-068 を追加)
    - ✅ 1.26. ユーザー回答の受付と記録 (版 11。Q-058 から Q-061、Q-065 から Q-068 の回答を受領)
    - ✅ 1.27. 回答の検証と簡易 ADR 反映 (版 12。全 Q を解決し、LADR-005、LADR-008、LADR-012 に反映)
    - ✅ 1.28. 確認の結果と回答の横断検証、WBS 見直し (版 12 までの全 Q を解決済みと確認。設計前の確認 U-08、U-09、U-14 で挙がった、設計で判断が要る点のうち、回答で決まっていないものを Q にする)
    - ✅ 1.29. U-08、U-09、U-14 の判断点の Q 化 (版 13。Q-069 から Q-079 を追加)
    - ✅ 1.30. 対話の指摘の反映 (版 14。Q-058 と LADR-008 の対象をユニキャストの GROUP と明記し、[Q-080](261219-porter-service-reorganization-discussion.md#q-080-tcp-group-の範囲のメンバーとの接続) を追加)
    - ✅ 1.31. ユーザー回答の受付と記録 (版 14。Q-069 から Q-080 の回答を受領)
    - ✅ 1.32. 回答の検証、簡易 ADR 反映、WBS 見直し (版 15。Q-069 から Q-080 を解決し、LADR-008、LADR-010、LADR-012、新しい LADR-013 に反映)
    - ✅ 1.33. 最終仕様の下書きの照合で見つかった不足の Q 化 (版 16。Q-081 から Q-083 を追加し、Q-058 と LADR-008 の対象の記載の誤りを直す)
    - ✅ 1.34. ユーザー回答の受付と記録 (版 16。Q-081 から Q-083 の回答を受領)
    - ✅ 1.35. 回答の検証、簡易 ADR 反映 (版 17。Q-081 から Q-083 を解決し、LADR-003、LADR-008、LADR-010 に反映)
    - ✅ 1.36. 最終仕様の Fable による検証の指摘の Q 化 (版 18。Q-084 から Q-091 を追加し、LADR-005 と LADR-006 の記載の漏れと誤りを直す)
    - ✅ 1.37. ユーザー回答の受付と記録 (版 18。Q-084 から Q-091 の回答を受領)
    - ✅ 1.38. 回答の検証、簡易 ADR 反映 (版 19。Q-084 から Q-091 を解決し、LADR-005、LADR-008、LADR-010、LADR-012 に反映。Q-086 の補足の検討から [Q-092](261219-porter-service-reorganization-discussion.md#q-092-peer_id-の値の上限に達した場合の扱い) を追加)
    - ✅ 1.39. ユーザー回答の受付と記録 (版 19。Q-092 の回答を受領)
    - ✅ 1.40. 回答の検証、簡易 ADR 反映 (版 20。Q-092 を解決し、LADR-005 に反映)
    - ✅ 1.41. Q-092 の補足の確認: 再利用、折り返し、使い回しされる値の洗い出し (GPT-6.3-Astra に委譲。`--dangerously-bypass-approvals-and-sandbox` で起動)
    - ✅ 1.42. 洗い出しの結果の検証と、必要な Q の追加 (版 21。Q-093 から Q-097 を追加。断片の結合の状態を消していない現行の不具合を BL-002 に記録)
    - ✅ 1.43. ユーザー回答の受付と記録 (版 21。Q-093 から Q-097 の回答を受領)
    - ✅ 1.44. 回答の検証、簡易 ADR 反映 (版 22。Q-093 から Q-097 を解決し、LADR-005、LADR-008、LADR-010 に反映)
    - ✅ 1.45. 再検証の指摘の Q 化 (版 23。Q-098 から Q-102 を追加し、LADR-010 の後の決定で置き換わった記載を直す)
    - ✅ 1.46. ユーザー回答の受付と記録 (版 23。Q-098 から Q-102 の回答を受領)
    - ✅ 1.47. 回答の検証、簡易 ADR 反映 (版 24。Q-098 から Q-102 を解決し、LADR-005、LADR-010 に反映)
    - ✅ 1.48. 改訂部分の検証の指摘の Q 化 (版 25。Q-103 から Q-107 を追加。LADR-005 の古い項目に後の決定の参照を足す)
    - ✅ 1.49. ユーザー回答の受付と記録 (版 25。Q-103 から Q-107 の回答を受領)
    - ✅ 1.50. 回答の検証、簡易 ADR 反映 (版 26。Q-103 から Q-107 を解決し、LADR-005、LADR-008、LADR-010、LADR-012 に反映)
    - ✅ 1.51. 最終仕様の改訂部分の検証で見つかった決定の要る点の質問 (版 27。Q-108 から Q-111)
    - ✅ 1.52. ユーザー回答の受付と記録 (版 27。Q-108 から Q-111 の回答を受領)
    - ✅ 1.53. 回答の検証、簡易 ADR 反映 (版 28。LADR-008、LADR-010、LADR-012)
- ✅ 2. 前提合意と残懸念の解消 (第 1 ゲート: 自動通過)
    - ✅ 2.1. 全論点の未解決事項・質問の解消確認 (Q-001 から Q-080 は解決済みか取り下げ。6 観点を確認済み)
    - ✅ 2.2. 方針確定・簡易 ADR 一致確認・合意版記録 (合意版: 版 15。LADR-001 から LADR-013 を解決済みの Q の最終回答と照合)
    - ✅ 2.3. 第 1 ゲートの再通過 (Q-001 から Q-083 は解決済みか取り下げ。合意版: 版 17)
    - ✅ 2.4. 第 1 ゲートの再通過 (Q-084 から Q-097 を解決。合意版 22)
    - ✅ 2.5. 第 1 ゲートの再通過 (Q-001 から Q-102 は解決済みか取り下げ。合意版 24)
    - ✅ 2.6. 第 1 ゲートの再通過 (Q-001 から Q-107 は解決済みか取り下げ。合意版 26)
    - ✅ 2.7. 第 1 ゲートの再通過 (Q-001 から Q-111 は解決済みか取り下げ。合意版 28)
- ✅ 3. 最終仕様 (`design.md`) の作成と承認の受付 (第 2 ゲート)
    - ✅ 3.1. 最終仕様 (`261219-porter-service-reorganization-design.md`) の作成 (GPT-6.3-Astra の下書きを、まとめ役が簡易 ADR と照合して仕上げる)
    - ✅ 3.2. 受入条件と整合性の確認 (簡易 ADR の決定と照合し、今回の受入条件 20 件、後続 7 件)
    - ✅ 3.3. 最終仕様への Fable の指摘、洗い出しの指摘、Q-084 から Q-097 の決定の反映 (design.md)
    - ✅ 3.4. 直した最終仕様の Fable による再検証 (Q-084 から Q-097 はすべて反映済み。新しい指摘は高 1、中 7、低 10)
    - ✅ 3.5. 再検証の指摘と Q-098 から Q-102 の決定の反映 (design.md)
    - ✅ 3.6. 3.5 の改訂部分の Fable による検証 (Q-098 から Q-102 は反映済み。新しい指摘は中 5、低 8。低の指摘と現行維持の中の 1 件は最終仕様へ反映済み)
    - ✅ 3.7. Q-103 から Q-107 の決定の反映 (design.md)
    - ✅ 3.8. 3.7 の改訂部分の Fable による検証 (高 1、中 8、低 10。決定の趣旨から一意に直せる点と設計の案は design.md に反映。決定の要る 4 点は Q-108 から Q-111 へ)
    - ✅ 3.9. Q-108 から Q-111 の決定の反映 (design.md。AC-04、AC-11、AC-12 と反映先)
    - ✅ 3.10. 最終仕様の承認の受付 (第 2 ゲート。承認済み)
- ✅ 4. 承認された最終仕様に従った作業の実施 (テスト配置の整理の porter の 2 項目の後に着手)
    - ✅ 4.1. 対象成果物の作成・更新 (フェーズ 1 から 3)
        - ✅ 4.1.1. cplat: 鍵導出 (HKDF)、自局のインターフェイスのアドレスの列挙、`mock_cplat` と testfw のモック (Q-112 と Q-113 の回答で関数の形が決まり、最終仕様の「cplat に鍵導出とアドレスの列挙を足す」の節に反映。GPT-6.3-Astra に委譲。`--dangerously-bypass-approvals-and-sandbox` で起動。make は 4.1.2 の作業者の終了を待ってから行う) (Linux で新設 3 と変更 1 のテスト ディレクトリが成功、.warn なし。ルート be9fe4ff。未確認: Windows と CI) (Windows と CI は、CI 51540417450 で確かめた)
        - ✅ 4.1.2. フェーズ 1: 種別と役割の直接比較を性質ごとの判定関数に置き換え (動作を変えない) (GPT-6.3-Astra に委譲。`--dangerously-bypass-approvals-and-sandbox` で起動。判定関数 18 個を足し、23 ファイルの 74 か所を置き換えた。74 か所 × 10 種別 × 2 役割の 1,480 通りで置き換えの前後の真理値が一致。新設の potrContextTest (期待値 330 件) を含む Linux の 28 ディレクトリ 703 件が成功し、`.warn` なし。traceRecorderTest は、4.1.1 の作業者が書き換えた `mock_cplat.h` と古い `libmock_cplat.a` の不一致で失敗したため、変更前のヘッダーで確かめた。未確認: porter 全体の回帰 (4.1.3)、Windows、CI、traceRecorderTest の通常の環境での再実行。確認方法: 4.1.1 の cplat のビルドの後に 4.1.3 で行う) (Windows と CI は、CI 51540417450 で確かめた)
        - ✅ 4.1.3. フェーズ 1 の porter 全体の回帰 (所要時間を示して確認を取る) (WSL: make は成功し、make test は 12:50 に終了。traceRecorderTest の 21 件だけが SIGSEGV で失敗し、ほかのディレクトリはすべて成功。原因は、そのディレクトリの traceRecorderTest.o が 08:06 に一時ディレクトリの古い mock_cplat.h の写しでコンパイルされたままで、依存ファイルがその写しを指していたため作り直されず、10:47 に作り直した libmock_cplat.a とリンクされた不一致 (Mock_cplat の破棄で落ちる)。mock_cplat の作り直しの後に、そのディレクトリを make clean から再実行して確かめる。Windows はルート 6df9ed37 で make と make test が成功し、68 ディレクトリで 1,179/1,179 件、警告と失敗は 0 件 (6,828 秒)。traceRecorderTest も 21/21 件で成功しており、WSL の失敗が古い .o によることを裏付けた。mockInterfacesTest も 2 回の修正の後に 1/1 件で成功。CI はルート 6df9ed37 で実行中) (2026-12-20 19:05 に WSL で traceRecorderTest を make clean から再実行し、21/21 件が成功。古い .o による失敗と確定)
        - ✅ 4.1.4. フェーズ 2: 列挙値、役割、名簿、設定検証、公開 API の共通部分、ヘッダーのメンバー ID、プロトコル版、セッション鍵 (agy の実装は 17 ディレクトリの 427 件が成功、警告 0。Q-114 から Q-116 は A で解決。送信のカウンターの上限の扱いは、最終仕様から一意に決まらないため [Q-117](261219-porter-service-reorganization-discussion.md#q-117-送信のカウンターが上限に達したときの新しいセッション) で確認中。文書 (api.md、protocol.md、config.md、機能仕様) の更新、porter 全体の回帰、Windows の確認は未実施) Q-117 から Q-142 はすべて解決し、最終仕様を改訂し、第 2 ゲートの再承認を受けた。実装を改訂後の仕様に合わせて直す。 改訂後の仕様に合わせた実装、文書 (config.md、protocol.md、sequence-data.md、fin-ordering.md、architecture.md、trace.md) の更新、porter 全体の回帰 (WSL、PASSED 899 行、内容のある .warn なし)、CI (実行 50753398002、Windows の porter のジョブを含む) が成功した。
        - ✅ 4.1.5. フェーズ 3: `unicast_raw_group` の送受信、通知、認証と暗号化
    - ✅ 4.2. 正本ドキュメント・コード コメントへの永続的知見の反映
    - ✅ 4.3. 局所テストおよび機械的検証の実施
    - ✅ 4.4. 受入条件への適合確認
    - ✅ 4.5. 簡易 ADR (`lightadr.md`) の最終確認
    - ✅ 4.6. 残課題一覧 (`backlog.md`) の再構築と整理、対策元の `261218-porter-service-reorganization-backlog.md` の最終状態の記録
- ✅ 5. 成果物の承認の受付 (第 3 ゲート)
    - ✅ 5.1. 成果物・検証結果・残課題の提示
    - ✅ 5.2. 成果物の承認の受付 (第 3 ゲート・終了処理)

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
| 目的・利用者 | 確認済み | [Q-001](261219-porter-service-reorganization-discussion.md#q-001-リポジトリの外の利用者の有無)、[Q-008](261219-porter-service-reorganization-discussion.md#q-008-資源の削減効果の合否基準)、[Q-019](261219-porter-service-reorganization-discussion.md#q-019-udp-ユニキャスト-group-の動的な加入) |
| 範囲・境界 | 確認済み | [Q-002](261219-porter-service-reorganization-discussion.md#q-002-この案件で実装まで進める範囲)、[Q-003](261219-porter-service-reorganization-discussion.md#q-003-後続の案件の分け方)、[Q-004](261219-porter-service-reorganization-discussion.md#q-004-フェーズの区切りの採否)、[Q-007](261219-porter-service-reorganization-discussion.md#q-007-未実装の通信種別の公開時期)、[Q-035](261219-porter-service-reorganization-discussion.md#q-035-旧種別の実装を削除する時期)、[Q-036](261219-porter-service-reorganization-discussion.md#q-036-旧双方向のシーケンス文書の扱い) |
| 入力・根拠 | 確認済み | [Q-033](261219-porter-service-reorganization-discussion.md#q-033-設計の前に確かめる未確認点)、[Q-034](261219-porter-service-reorganization-discussion.md#q-034-os-の動作を確かめる手段) |
| 整合性・依存関係 | 確認済み | [Q-005](261219-porter-service-reorganization-discussion.md#q-005-判定関数への置き換えの先行)、[Q-006](261219-porter-service-reorganization-discussion.md#q-006-udp-と-tcp-の実装順)、[Q-009](261219-porter-service-reorganization-discussion.md#q-009-役割の列挙子の名前)、[Q-010](261219-porter-service-reorganization-discussion.md#q-010-通信種別の列挙値の番号)、[Q-011](261219-porter-service-reorganization-discussion.md#q-011-旧設定名を読み込んだ場合の扱い)、[Q-012](261219-porter-service-reorganization-discussion.md#q-012-group-のポートの設定キー)、[Q-013](261219-porter-service-reorganization-discussion.md#q-013-メンバー定義の書式)、[Q-014](261219-porter-service-reorganization-discussion.md#q-014-自局のメンバー-id-を渡す-api-の形)、[Q-015](261219-porter-service-reorganization-discussion.md#q-015-メンバー-id-と-peer_id-の関係)、[Q-016](261219-porter-service-reorganization-discussion.md#q-016-送信者の識別方法とパケット形式)、[Q-021](261219-porter-service-reorganization-discussion.md#q-021-片方向の種別に渡した-peer_id-の扱い)、[Q-022](261219-porter-service-reorganization-discussion.md#q-022-共通宛先の-group-で個別送信を拒否する戻り値)、[Q-029](261219-porter-service-reorganization-discussion.md#q-029-片方向-tcp-の構造の載せ替え)、[Q-030](261219-porter-service-reorganization-discussion.md#q-030-認証と暗号化の方針を決める時期) |
| 実現性・例外 | 確認済み | [Q-017](261219-porter-service-reorganization-discussion.md#q-017-自局から戻ったデータの除外方法)、[Q-018](261219-porter-service-reorganization-discussion.md#q-018-同一ホストの複数参加者の対応範囲)、[Q-020](261219-porter-service-reorganization-discussion.md#q-020-マルチキャストとブロードキャストの-group-の参加者の列挙)、[Q-023](261219-porter-service-reorganization-discussion.md#q-023-非ブロッキングの全員送信で空きが足りない場合)、[Q-024](261219-porter-service-reorganization-discussion.md#q-024-ブロッキングの全員送信の部分的な失敗の戻り値)、[Q-025](261219-porter-service-reorganization-discussion.md#q-025-片方向-raw-ユニキャストの送信役への通知)、[Q-026](261219-porter-service-reorganization-discussion.md#q-026-group-での個別切断の-api)、[Q-027](261219-porter-service-reorganization-discussion.md#q-027-ブロードキャスト-group-のソケット構成)、[Q-028](261219-porter-service-reorganization-discussion.md#q-028-tcp-group-の受け付けの並行化)、[Q-031](261219-porter-service-reorganization-discussion.md#q-031-同じ鍵でのノンスの重複の避け方)、[Q-032](261219-porter-service-reorganization-discussion.md#q-032-証明書方式の-group-への対応時期) |
| 受入条件・検証 | 確認済み | [Q-037](261219-porter-service-reorganization-discussion.md#q-037-検証を行う環境と全体テストの時期)、[Q-038](261219-porter-service-reorganization-discussion.md#q-038-複数ホストの結合テストの範囲)、[Q-039](261219-porter-service-reorganization-discussion.md#q-039-受け入れ条件の出どころ)、[Q-008](261219-porter-service-reorganization-discussion.md#q-008-資源の削減効果の合否基準) |

## 質問一覧

| Q-ID | 論点 | 状態 | 依存・関連 | 反映先の決定 |
| --- | --- | --- | --- | --- |
| [Q-001](261219-porter-service-reorganization-discussion.md#q-001-リポジトリの外の利用者の有無) | リポジトリの外の利用者の有無 | 解決済み | なし | [LADR-001](261219-porter-service-reorganization-lightadr.md#ladr-001-前提と互換性の方針) |
| [Q-002](261219-porter-service-reorganization-discussion.md#q-002-この案件で実装まで進める範囲) | この案件で実装まで進める範囲 | 解決済み | Q-003、Q-004、Q-007 | [LADR-002](261219-porter-service-reorganization-lightadr.md#ladr-002-案件の範囲とフェーズ) |
| [Q-003](261219-porter-service-reorganization-discussion.md#q-003-後続の案件の分け方) | 後続の案件の分け方 | 解決済み | Q-002、Q-004 | [LADR-002](261219-porter-service-reorganization-lightadr.md#ladr-002-案件の範囲とフェーズ) |
| [Q-004](261219-porter-service-reorganization-discussion.md#q-004-フェーズの区切りの採否) | フェーズの区切りの採否 | 解決済み | Q-002、Q-005、Q-006 | [LADR-002](261219-porter-service-reorganization-lightadr.md#ladr-002-案件の範囲とフェーズ) |
| [Q-005](261219-porter-service-reorganization-discussion.md#q-005-判定関数への置き換えの先行) | 判定関数への置き換えの先行 | 解決済み | Q-004、Q-037 | [LADR-002](261219-porter-service-reorganization-lightadr.md#ladr-002-案件の範囲とフェーズ) |
| [Q-006](261219-porter-service-reorganization-discussion.md#q-006-udp-と-tcp-の実装順) | UDP と TCP の実装順 | 解決済み | Q-002、Q-004 | [LADR-002](261219-porter-service-reorganization-lightadr.md#ladr-002-案件の範囲とフェーズ) |
| [Q-007](261219-porter-service-reorganization-discussion.md#q-007-未実装の通信種別の公開時期) | 未実装の通信種別の公開時期 | 解決済み | Q-002、Q-010 | [LADR-003](261219-porter-service-reorganization-lightadr.md#ladr-003-通信種別と役割の名前と番号) |
| [Q-008](261219-porter-service-reorganization-discussion.md#q-008-資源の削減効果の合否基準) | 資源の削減効果の合否基準 | 解決済み | Q-028、Q-039 | [LADR-007](261219-porter-service-reorganization-lightadr.md#ladr-007-資源の削減効果の合否基準) |
| [Q-009](261219-porter-service-reorganization-discussion.md#q-009-役割の列挙子の名前) | 役割の列挙子の名前 | 解決済み | Q-013 | [LADR-003](261219-porter-service-reorganization-lightadr.md#ladr-003-通信種別と役割の名前と番号) |
| [Q-010](261219-porter-service-reorganization-discussion.md#q-010-通信種別の列挙値の番号) | 通信種別の列挙値の番号 | 解決済み | Q-001、Q-007、Q-011 | [LADR-003](261219-porter-service-reorganization-lightadr.md#ladr-003-通信種別と役割の名前と番号) |
| [Q-011](261219-porter-service-reorganization-discussion.md#q-011-旧設定名を読み込んだ場合の扱い) | 旧設定名を読み込んだ場合の扱い | 解決済み | Q-001、Q-010、Q-035 | [LADR-003](261219-porter-service-reorganization-lightadr.md#ladr-003-通信種別と役割の名前と番号) |
| [Q-012](261219-porter-service-reorganization-discussion.md#q-012-group-のポートの設定キー) | GROUP のポートの設定キー | 解決済み | Q-013 | [LADR-004](261219-porter-service-reorganization-lightadr.md#ladr-004-group-の設定の書式) |
| [Q-013](261219-porter-service-reorganization-discussion.md#q-013-メンバー定義の書式) | メンバー定義の書式 | 解決済み | Q-012、Q-015、Q-020 | [LADR-004](261219-porter-service-reorganization-lightadr.md#ladr-004-group-の設定の書式) |
| [Q-014](261219-porter-service-reorganization-discussion.md#q-014-自局のメンバー-id-を渡す-api-の形) | 自局のメンバー ID を渡す API の形 | 解決済み | Q-001、Q-015 | [LADR-005](261219-porter-service-reorganization-lightadr.md#ladr-005-自局のメンバー-id-の渡し方) |
| [Q-015](261219-porter-service-reorganization-discussion.md#q-015-メンバー-id-と-peer_id-の関係) | メンバー ID と peer_id の関係 | 解決済み (決定は Q-054 で置き換え) | Q-014、Q-016、Q-020 | [LADR-005](261219-porter-service-reorganization-lightadr.md#ladr-005-自局のメンバー-id-の渡し方) |
| [Q-016](261219-porter-service-reorganization-discussion.md#q-016-送信者の識別方法とパケット形式) | 送信者の識別方法とパケット形式 | 解決済み | Q-001、Q-015、Q-017、Q-018、Q-020、Q-031 | [LADR-006](261219-porter-service-reorganization-lightadr.md#ladr-006-送信者の識別) |
| [Q-017](261219-porter-service-reorganization-discussion.md#q-017-自局から戻ったデータの除外方法) | 自局から戻ったデータの除外方法 | 解決済み | Q-016、Q-018、Q-033 | [LADR-006](261219-porter-service-reorganization-lightadr.md#ladr-006-送信者の識別) |
| [Q-018](261219-porter-service-reorganization-discussion.md#q-018-同一ホストの複数参加者の対応範囲) | 同一ホストの複数参加者の対応範囲 | 解決済み | Q-016、Q-027、Q-033、Q-038 | [LADR-006](261219-porter-service-reorganization-lightadr.md#ladr-006-送信者の識別) |
| [Q-019](261219-porter-service-reorganization-discussion.md#q-019-udp-ユニキャスト-group-の動的な加入) | UDP ユニキャスト GROUP の動的な加入 | 解決済み | Q-013、Q-020、Q-035、Q-040〜Q-045 | [LADR-005](261219-porter-service-reorganization-lightadr.md#ladr-005-自局のメンバー-id-の渡し方) |
| [Q-020](261219-porter-service-reorganization-discussion.md#q-020-マルチキャストとブロードキャストの-group-の参加者の列挙) | マルチキャストとブロードキャストの GROUP の参加者の列挙 | 解決済み | Q-013、Q-015、Q-016、Q-019 | [LADR-004](261219-porter-service-reorganization-lightadr.md#ladr-004-group-の設定の書式) |
| [Q-021](261219-porter-service-reorganization-discussion.md#q-021-片方向の種別に渡した-peer_id-の扱い) | 片方向の種別に渡した peer_id の扱い | 解決済み | Q-022 | [LADR-008](261219-porter-service-reorganization-lightadr.md#ladr-008-送信の検査と戻り値と通知) |
| [Q-022](261219-porter-service-reorganization-discussion.md#q-022-共通宛先の-group-で個別送信を拒否する戻り値) | 共通宛先の GROUP で個別送信を拒否する戻り値 | 解決済み | Q-021 | [LADR-008](261219-porter-service-reorganization-lightadr.md#ladr-008-送信の検査と戻り値と通知) |
| [Q-023](261219-porter-service-reorganization-discussion.md#q-023-非ブロッキングの全員送信で空きが足りない場合) | 非ブロッキングの全員送信で空きが足りない場合 | 解決済み | Q-024 | [LADR-008](261219-porter-service-reorganization-lightadr.md#ladr-008-送信の検査と戻り値と通知) |
| [Q-024](261219-porter-service-reorganization-discussion.md#q-024-ブロッキングの全員送信の部分的な失敗の戻り値) | ブロッキングの全員送信の部分的な失敗の戻り値 | 解決済み | Q-023 | LADR-008 |
| [Q-025](261219-porter-service-reorganization-discussion.md#q-025-片方向-raw-ユニキャストの送信役への通知) | 片方向 RAW ユニキャストの送信役への通知 | 解決済み | Q-021 | [LADR-008](261219-porter-service-reorganization-lightadr.md#ladr-008-送信の検査と戻り値と通知) |
| [Q-026](261219-porter-service-reorganization-discussion.md#q-026-group-での個別切断の-api) | GROUP での個別切断の API | 解決済み | Q-019、Q-035 | [LADR-008](261219-porter-service-reorganization-lightadr.md#ladr-008-送信の検査と戻り値と通知) |
| [Q-027](261219-porter-service-reorganization-discussion.md#q-027-ブロードキャスト-group-のソケット構成) | ブロードキャスト GROUP のソケット構成 | 解決済み | Q-018、Q-033 | LADR-012 |
| [Q-028](261219-porter-service-reorganization-discussion.md#q-028-tcp-group-の受け付けの並行化) | TCP GROUP の受け付けの並行化 | 解決済み | Q-006、Q-008、Q-029 | LADR-012 |
| [Q-029](261219-porter-service-reorganization-discussion.md#q-029-片方向-tcp-の構造の載せ替え) | 片方向 TCP の構造の載せ替え | 解決済み | Q-006、Q-028 | [LADR-009](261219-porter-service-reorganization-lightadr.md#ladr-009-移行の進め方と文書) |
| [Q-030](261219-porter-service-reorganization-discussion.md#q-030-認証と暗号化の方針を決める時期) | 認証と暗号化の方針を決める時期 | 解決済み | Q-016、Q-031、Q-032、Q-033 | [LADR-010](261219-porter-service-reorganization-lightadr.md#ladr-010-認証と暗号化の方針) |
| [Q-031](261219-porter-service-reorganization-discussion.md#q-031-同じ鍵でのノンスの重複の避け方) | 同じ鍵でのノンスの重複の避け方 | 解決済み | Q-016、Q-030 | [LADR-010](261219-porter-service-reorganization-lightadr.md#ladr-010-認証と暗号化の方針) |
| [Q-032](261219-porter-service-reorganization-discussion.md#q-032-証明書方式の-group-への対応時期) | 証明書方式の GROUP への対応時期 | 解決済み | Q-030、Q-033 | [LADR-010](261219-porter-service-reorganization-lightadr.md#ladr-010-認証と暗号化の方針) |
| [Q-033](261219-porter-service-reorganization-discussion.md#q-033-設計の前に確かめる未確認点) | 設計の前に確かめる未確認点 | 解決済み | Q-001、Q-002、Q-034 | [LADR-011](261219-porter-service-reorganization-lightadr.md#ladr-011-設計前の確認と検証の方法) |
| [Q-034](261219-porter-service-reorganization-discussion.md#q-034-os-の動作を確かめる手段) | OS の動作を確かめる手段 | 解決済み | Q-033、Q-037 | [LADR-011](261219-porter-service-reorganization-lightadr.md#ladr-011-設計前の確認と検証の方法) |
| [Q-035](261219-porter-service-reorganization-discussion.md#q-035-旧種別の実装を削除する時期) | 旧種別の実装を削除する時期 | 解決済み | Q-002、Q-011、Q-019、Q-026、Q-036 | [LADR-009](261219-porter-service-reorganization-lightadr.md#ladr-009-移行の進め方と文書) |
| [Q-036](261219-porter-service-reorganization-discussion.md#q-036-旧双方向のシーケンス文書の扱い) | 旧双方向のシーケンス文書の扱い | 解決済み | Q-035 | [LADR-009](261219-porter-service-reorganization-lightadr.md#ladr-009-移行の進め方と文書) |
| [Q-037](261219-porter-service-reorganization-discussion.md#q-037-検証を行う環境と全体テストの時期) | 検証を行う環境と全体テストの時期 | 解決済み | Q-005、Q-034、Q-038 | [LADR-011](261219-porter-service-reorganization-lightadr.md#ladr-011-設計前の確認と検証の方法) |
| [Q-038](261219-porter-service-reorganization-discussion.md#q-038-複数ホストの結合テストの範囲) | 複数ホストの結合テストの範囲 | 解決済み | Q-018、Q-037、Q-039 | [LADR-011](261219-porter-service-reorganization-lightadr.md#ladr-011-設計前の確認と検証の方法) |
| [Q-039](261219-porter-service-reorganization-discussion.md#q-039-受け入れ条件の出どころ) | 受け入れ条件の出どころ | 解決済み | Q-002、Q-008、Q-038 | [LADR-011](261219-porter-service-reorganization-lightadr.md#ladr-011-設計前の確認と検証の方法) |
| [Q-040](261219-porter-service-reorganization-discussion.md#q-040-cidr-を書いたメンバーの意味) | CIDR を書いたメンバーの意味 | 解決済み (決定は Q-053 で置き換え) | Q-019、Q-041、Q-044、Q-045、Q-047〜Q-051 | [LADR-005](261219-porter-service-reorganization-lightadr.md#ladr-005-自局のメンバー-id-の渡し方) |
| [Q-041](261219-porter-service-reorganization-discussion.md#q-041-cidr-のメンバーの実際のアドレスの知り方) | CIDR のメンバーの実際のアドレスの知り方 | 解決済み | Q-016、Q-019、Q-040、Q-042 | [LADR-006](261219-porter-service-reorganization-lightadr.md#ladr-006-送信者の識別) |
| [Q-042](261219-porter-service-reorganization-discussion.md#q-042-アドレスが分かる前の-cidr-のメンバーへの送信) | アドレスが分かる前の CIDR のメンバーへの送信 | 取り下げ | Q-041、Q-043 | なし (Q-050、Q-051 に置き換え) |
| [Q-043](261219-porter-service-reorganization-discussion.md#q-043-アドレスが分かる前の相手への個別送信の戻り値) | アドレスが分かる前の相手への個別送信の戻り値 | 取り下げ | Q-042 | なし (Q-050、Q-051 に置き換え) |
| [Q-044](261219-porter-service-reorganization-discussion.md#q-044-自局のメンバー-id-を自動で決める照合の規則) | 自局のメンバー ID を自動で決める照合の規則 | 解決済み | Q-014、Q-018、Q-040、Q-045 | [LADR-005](261219-porter-service-reorganization-lightadr.md#ladr-005-自局のメンバー-id-の渡し方) |
| [Q-045](261219-porter-service-reorganization-discussion.md#q-045-名簿のアドレスの範囲の重なり) | 名簿のアドレスの範囲の重なり | 解決済み | Q-040、Q-044 | [LADR-004](261219-porter-service-reorganization-lightadr.md#ladr-004-group-の設定の書式) |
| [Q-046](261219-porter-service-reorganization-discussion.md#q-046-マルチキャストとブロードキャストの-group-の名簿の中身) | マルチキャストとブロードキャストの GROUP の名簿の中身 | 解決済み | Q-020、Q-044 | [LADR-004](261219-porter-service-reorganization-lightadr.md#ladr-004-group-の設定の書式) |
| [Q-047](261219-porter-service-reorganization-discussion.md#q-047-範囲で書いたメンバーの-id-の書き方) | 範囲で書いたメンバーの ID の書き方 | 解決済み | Q-013、Q-040、Q-048 | [LADR-005](261219-porter-service-reorganization-lightadr.md#ladr-005-自局のメンバー-id-の渡し方) |
| [Q-048](261219-porter-service-reorganization-discussion.md#q-048-範囲で書いたメンバーの経路ごとの範囲の対応) | 範囲で書いたメンバーの経路ごとの範囲の対応 | 取り下げ | Q-040、Q-044、Q-047 | なし (Q-053 から Q-058 に置き換え) |
| [Q-049](261219-porter-service-reorganization-discussion.md#q-049-範囲で書いたメンバーの受信の状態の確保) | 範囲で書いたメンバーの受信の状態の確保 | 取り下げ | Q-008、Q-040 | なし (Q-053 から Q-058 に置き換え) |
| [Q-050](261219-porter-service-reorganization-discussion.md#q-050-範囲で書いたメンバーへの全員送信の対象) | 範囲で書いたメンバーへの全員送信の対象 | 取り下げ | Q-040、Q-049、Q-051 | なし (Q-053 から Q-058 に置き換え) |
| [Q-051](261219-porter-service-reorganization-discussion.md#q-051-まだ受信していない範囲のメンバーへの個別送信) | まだ受信していない範囲のメンバーへの個別送信 | 取り下げ | Q-049、Q-050 | なし (Q-053 から Q-058 に置き換え) |
| [Q-052](261219-porter-service-reorganization-discussion.md#q-052-サイジングの案内を書く文書) | サイジングの案内を書く文書 | 解決済み | Q-008、Q-023、Q-049 | LADR-008 |
| [Q-053](261219-porter-service-reorganization-discussion.md#q-053-範囲で書いたメンバーの-id-とピアの区別の方法の転換) | 範囲で書いたメンバーの ID とピアの区別の方法の転換 | 解決済み | Q-015、Q-019、Q-040、Q-044、Q-047 | [LADR-005](261219-porter-service-reorganization-lightadr.md#ladr-005-自局のメンバー-id-の渡し方) |
| [Q-054](261219-porter-service-reorganization-discussion.md#q-054-端局の組で区別するピアの-peer_id) | 端局の組で区別するピアの peer_id | 解決済み | Q-015、Q-026、Q-053 | [LADR-005](261219-porter-service-reorganization-lightadr.md#ladr-005-自局のメンバー-id-の渡し方) |
| [Q-055](261219-porter-service-reorganization-discussion.md#q-055-受信の状態をオンデマンドで確保する対象) | 受信の状態をオンデマンドで確保する対象 | 解決済み | Q-008、Q-047、Q-052 | LADR-012 |
| [Q-056](261219-porter-service-reorganization-discussion.md#q-056-範囲のメンバーから受け入れる端局の数の上限) | 範囲のメンバーから受け入れる端局の数の上限 | 解決済み | Q-052、Q-055 | LADR-012 |
| [Q-057](261219-porter-service-reorganization-discussion.md#q-057-範囲で書いたメンバーの端局の経路をまたいだ対応) | 範囲で書いたメンバーの端局の経路をまたいだ対応 | 解決済み | Q-041、Q-053 | LADR-005 |
| [Q-058](261219-porter-service-reorganization-discussion.md#q-058-まだ受信していない端局と範囲への全員送信) | まだ受信していない端局と範囲への全員送信 | 解決済み | Q-027、Q-053、Q-054 | LADR-008 |
| [Q-059](261219-porter-service-reorganization-discussion.md#q-059-ブロードキャスト-group-の経路ごとのソケットの構成) | ブロードキャスト GROUP の経路ごとのソケットの構成 | 解決済み | Q-012、Q-018、Q-027、Q-046 | LADR-012 |
| [Q-060](261219-porter-service-reorganization-discussion.md#q-060-送信先を指定するための-peer_id-の引き方) | 送信先を指定するための peer_id の引き方 | 解決済み | Q-054、Q-057、Q-061 | LADR-005 |
| [Q-061](261219-porter-service-reorganization-discussion.md#q-061-まだ受信していない範囲の端局のアドレスを指定した場合) | まだ受信していない範囲の端局のアドレスを指定した場合 | 解決済み | Q-053、Q-056、Q-058、Q-060 | LADR-005 |
| [Q-062](261219-porter-service-reorganization-discussion.md#q-062-範囲のメンバーに自局が含まれる場合の自局から戻ったデータの照合) | 範囲のメンバーに自局が含まれる場合の自局から戻ったデータの照合 | 解決済み | Q-017、Q-018、Q-053、Q-063、Q-064 | LADR-006 |
| [Q-063](261219-porter-service-reorganization-discussion.md#q-063-共通宛先の-group-で送信者を利用側に区別して見せるか) | 共通宛先の GROUP で送信者を利用側に区別して見せるか | 解決済み | Q-020、Q-026、Q-046、Q-054、Q-062 | LADR-008 |
| [Q-064](261219-porter-service-reorganization-discussion.md#q-064-自局から戻ったデータの照合の鍵の確定) | 自局から戻ったデータの照合の鍵の確定 | 解決済み | Q-017、Q-018、Q-059、Q-062 | LADR-006 |
| [Q-065](261219-porter-service-reorganization-discussion.md#q-065-相手ごとの結果を受け取る引数の置き場所) | 相手ごとの結果を受け取る引数の置き場所 | 解決済み | Q-001、Q-024、Q-066、Q-067 | LADR-008 |
| [Q-066](261219-porter-service-reorganization-discussion.md#q-066-相手ごとの結果の形と領域) | 相手ごとの結果の形と領域 | 解決済み | Q-024、Q-056、Q-065、Q-067 | LADR-008 |
| [Q-067](261219-porter-service-reorganization-discussion.md#q-067-一部の相手だけ失敗した場合の戻り値) | 一部の相手だけ失敗した場合の戻り値 | 解決済み | Q-023、Q-024、Q-065、Q-066 | LADR-008 |
| [Q-068](261219-porter-service-reorganization-discussion.md#q-068-範囲の端局が新しいセッションで送ってきた場合) | 範囲の端局が新しいセッションで送ってきた場合 | 解決済み | Q-018、Q-054、Q-056、Q-057、Q-060 | LADR-005 |
| [Q-069](261219-porter-service-reorganization-discussion.md#q-069-raw-ユニキャスト-group-の接続の通知の契機) | RAW ユニキャスト GROUP の接続の通知の契機 | 解決済み | Q-058、Q-063、Q-070 | LADR-008 |
| [Q-070](261219-porter-service-reorganization-discussion.md#q-070-group-で死活監視を無効にした場合) | GROUP で死活監視を無効にした場合 | 解決済み | Q-056、Q-058、Q-069 | LADR-008 |
| [Q-071](261219-porter-service-reorganization-discussion.md#q-071-共通宛先の-group-の経路の通知) | 共通宛先の GROUP の経路の通知 | 解決済み | Q-063 | LADR-008 |
| [Q-072](261219-porter-service-reorganization-discussion.md#q-072-group-の経路の優先グループを評価する単位) | GROUP の経路の優先グループを評価する単位 | 解決済み | Q-073 | LADR-013 |
| [Q-073](261219-porter-service-reorganization-discussion.md#q-073-共通宛先の-group-の送出経路の選び方) | 共通宛先の GROUP の送出経路の選び方 | 解決済み | Q-072 | LADR-013 |
| [Q-074](261219-porter-service-reorganization-discussion.md#q-074-事前共有鍵方式のセッション鍵の導出の入力) | 事前共有鍵方式のセッション鍵の導出の入力 | 解決済み | Q-031、Q-075 | LADR-010 |
| [Q-075](261219-porter-service-reorganization-discussion.md#q-075-鍵の導出関数の提供先) | 鍵の導出関数の提供先 | 解決済み | Q-074 | LADR-010 |
| [Q-076](261219-porter-service-reorganization-discussion.md#q-076-raw-ユニキャスト-group-の-dtls-を始める側) | RAW ユニキャスト GROUP の DTLS を始める側 | 解決済み | Q-077、Q-078 | LADR-010 |
| [Q-077](261219-porter-service-reorganization-discussion.md#q-077-証明書と名簿のメンバーの対応) | 証明書と名簿のメンバーの対応 | 解決済み | Q-016、Q-076 | LADR-010 |
| [Q-078](261219-porter-service-reorganization-discussion.md#q-078-鍵が未確立の相手を含む全員送信) | 鍵が未確立の相手を含む全員送信 | 解決済み | Q-058、Q-065、Q-067、Q-076 | LADR-010 |
| [Q-079](261219-porter-service-reorganization-discussion.md#q-079-認証中の相手の状態の上限) | 認証中の相手の状態の上限 | 解決済み | Q-056、Q-077 | LADR-010 |
| [Q-080](261219-porter-service-reorganization-discussion.md#q-080-tcp-group-の範囲のメンバーとの接続) | TCP GROUP の範囲のメンバーとの接続 | 解決済み | Q-028、Q-053、Q-058 | LADR-012 |
| [Q-081](261219-porter-service-reorganization-discussion.md#q-081-raw-でないユニキャスト-group-の全員送信の対象) | RAW でないユニキャスト GROUP の全員送信の対象 | 解決済み | Q-024、Q-058、Q-069 | LADR-008、LADR-023 |
| [Q-082](261219-porter-service-reorganization-discussion.md#q-082-同じ-id-の複数の端局へ送る系列のノンス) | 同じ ID の複数の端局へ送る系列のノンス | 解決済み | Q-031、Q-074 | LADR-010 |
| [Q-083](261219-porter-service-reorganization-discussion.md#q-083-移行の間の通信種別の番号) | 移行の間の通信種別の番号 | 解決済み | Q-001、Q-010 | LADR-003 |
| [Q-084](261219-porter-service-reorganization-discussion.md#q-084-範囲の端局との-dtls-を始める側) | 範囲の端局との DTLS を始める側 | 解決済み | Q-061、Q-076、Q-080 | LADR-010 |
| [Q-085](261219-porter-service-reorganization-discussion.md#q-085-切断した範囲の端局のピアの扱い) | 切断した範囲の端局のピアの扱い | 解決済み | Q-026、Q-054、Q-068、Q-070、Q-086 | LADR-005 |
| [Q-086](261219-porter-service-reorganization-discussion.md#q-086-解放した-peer_id-の再利用) | 解放した peer_id の再利用 | 解決済み | Q-085 | LADR-005 |
| [Q-087](261219-porter-service-reorganization-discussion.md#q-087-メンバー-id-を持たない種別の鍵の導出) | メンバー ID を持たない種別の鍵の導出 | 解決済み | Q-074、Q-082 | LADR-010 |
| [Q-088](261219-porter-service-reorganization-discussion.md#q-088-raw-ユニキャスト-group-の全員送信の対象が-0-人の場合) | RAW ユニキャスト GROUP の全員送信の対象が 0 人の場合 | 解決済み | Q-058、Q-081 | LADR-008 |
| [Q-089](261219-porter-service-reorganization-discussion.md#q-089-証明書の名前の項目と既存の-peer_names-の関係) | 証明書の名前の項目と既存の peer_names の関係 | 解決済み | Q-077 | LADR-010 |
| [Q-090](261219-porter-service-reorganization-discussion.md#q-090-自局のアドレスがない経路を開く場合) | 自局のアドレスがない経路を開く場合 | 解決済み | Q-041、Q-044 | LADR-012 |
| [Q-091](261219-porter-service-reorganization-discussion.md#q-091-group-で監視の期限を無効にした場合) | GROUP で監視の期限を無効にした場合 | 解決済み | Q-070 | LADR-008 |
| [Q-092](261219-porter-service-reorganization-discussion.md#q-092-peer_id-の値の上限に達した場合の扱い) | peer_id の値の上限に達した場合の扱い | 解決済み | Q-001、Q-086 | LADR-005 |
| [Q-093](261219-porter-service-reorganization-discussion.md#q-093-共有のノンスのカウンターと受信側の再送攻撃の検出の窓) | 共有のノンスのカウンターと受信側の再送攻撃の検出の窓 | 解決済み | Q-082、Q-092 | LADR-010 |
| [Q-094](261219-porter-service-reorganization-discussion.md#q-094-開始時刻の小さい新しいセッションの扱い) | 開始時刻の小さい新しいセッションの扱い | 解決済み | Q-068、Q-085 | LADR-005 |
| [Q-095](261219-porter-service-reorganization-discussion.md#q-095-解放した範囲の端局のセッションから遅れて届いたパケット) | 解放した範囲の端局のセッションから遅れて届いたパケット | 解決済み | Q-085 | LADR-005 |
| [Q-096](261219-porter-service-reorganization-discussion.md#q-096-範囲のアドレスが別の端局へ割り当て直された場合) | 範囲のアドレスが別の端局へ割り当て直された場合 | 解決済み | Q-068、Q-085 | LADR-005 |
| [Q-097](261219-porter-service-reorganization-discussion.md#q-097-セッションの更新と切断の前に積んだ送信待ちのデータ) | セッションの更新と切断の前に積んだ送信待ちのデータ | 解決済み | Q-068、Q-085 | LADR-008 |
| [Q-098](261219-porter-service-reorganization-discussion.md#q-098-raw-の欠番と満杯による切断での範囲の端局の扱い) | RAW の欠番と満杯による切断での範囲の端局の扱い | 解決済み | Q-085 | LADR-005 |
| [Q-099](261219-porter-service-reorganization-discussion.md#q-099-解放したセッションの記録の対象と期限) | 解放したセッションの記録の対象と期限 | 解決済み | Q-095、Q-100 | LADR-005 |
| [Q-100](261219-porter-service-reorganization-discussion.md#q-100-固定の相手の個別切断と-fin-の後の同じセッション) | 固定の相手の個別切断と FIN の後の同じセッション | 解決済み | Q-085、Q-099 | LADR-005 |
| [Q-101](261219-porter-service-reorganization-discussion.md#q-101-group-の証明書方式の方針を決める範囲) | GROUP の証明書方式の方針を決める範囲 | 解決済み | Q-030、Q-080、Q-084 | LADR-010 |
| [Q-102](261219-porter-service-reorganization-discussion.md#q-102-fin-を送ってからのアドレスの持ち替え) | FIN を送ってからのアドレスの持ち替え | 解決済み | Q-085、Q-094、Q-096 | LADR-005 |
| [Q-103](261219-porter-service-reorganization-discussion.md#q-103-証明書方式での記録とセッションの新旧の検査の時点) | 証明書方式での記録とセッションの新旧の検査の時点 | 解決済み | Q-084、Q-099 | LADR-010 |
| [Q-104](261219-porter-service-reorganization-discussion.md#q-104-個別切断した相手への送信) | 個別切断した相手への送信 | 解決済み | Q-099、Q-100 | LADR-008 |
| [Q-105](261219-porter-service-reorganization-discussion.md#q-105-範囲に入る自局のアドレスが-1-つの経路に-2-つ以上ある場合) | 範囲に入る自局のアドレスが 1 つの経路に 2 つ以上ある場合 | 解決済み | Q-090、Q-096 | LADR-012 |
| [Q-106](261219-porter-service-reorganization-discussion.md#q-106-未送信のデータを捨てる切断の範囲) | 未送信のデータを捨てる切断の範囲 | 解決済み | Q-097、Q-098 | LADR-008 |
| [Q-107](261219-porter-service-reorganization-discussion.md#q-107-期限切れで解放した範囲の端局の古いパケットの再送) | 期限切れで解放した範囲の端局の古いパケットの再送 | 解決済み | Q-093、Q-099 | LADR-010 |
| [Q-108](261219-porter-service-reorganization-discussion.md#q-108-証明書方式で鍵を捨てた後の残した未送信のデータ) | 証明書方式で鍵を捨てた後の残した未送信のデータ | 解決済み | Q-103、Q-106 | LADR-008 |
| [Q-109](261219-porter-service-reorganization-discussion.md#q-109-個別切断した範囲の端局への個別送信の戻り値) | 個別切断した範囲の端局への個別送信の戻り値 | 解決済み | Q-104 | LADR-008 |
| [Q-110](261219-porter-service-reorganization-discussion.md#q-110-渡した-bind-のアドレスが-open-の時点で自局にない場合) | 渡した bind のアドレスが open の時点で自局にない場合 | 解決済み | Q-090、Q-105 | LADR-012 |
| [Q-111](261219-porter-service-reorganization-discussion.md#q-111-解放したセッションの記録の期限の後の再送) | 解放したセッションの記録の期限の後の再送 | 解決済み | Q-099、Q-107 | LADR-010 |
| [Q-112](261219-porter-service-reorganization-discussion.md#q-112-cplat-の鍵導出-hkdf-の関数の形) | cplat の鍵導出 (HKDF) の関数の形 | 解決済み | Q-113 | LADR-014 |
| [Q-113](261219-porter-service-reorganization-discussion.md#q-113-cplat-の自局のインターフェイスのアドレスの列挙の関数の形) | cplat の自局のインターフェイスのアドレスの列挙の関数の形 | 解決済み | Q-112 | LADR-014 |
| [Q-114](261219-porter-service-reorganization-discussion.md#q-114-フェーズ-2-で追加する公開の型とメンバーの名前) | フェーズ 2 で追加する公開の型とメンバーの名前 | 解決済み | フェーズ 2 の実装 (4.1.4) | LADR-015 |
| [Q-115](261219-porter-service-reorganization-discussion.md#q-115-事前共有鍵からセッション鍵を導出する入力のバイト列) | 事前共有鍵からセッション鍵を導出する入力のバイト列 | 解決済み | フェーズ 2 の実装 (4.1.4) | LADR-015 |
| [Q-116](261219-porter-service-reorganization-discussion.md#q-116-group-以外の種別で検索の-api-を呼んだときの戻り値) | GROUP 以外の種別で検索の API を呼んだときの戻り値 | 解決済み | フェーズ 2 の実装 (4.1.4) | LADR-015 |
| [Q-117](261219-porter-service-reorganization-discussion.md#q-117-送信のカウンターが上限に達したときの新しいセッション) | 送信のカウンターが上限に達したときの新しいセッション | 解決済み | [Q-082](261219-porter-service-reorganization-discussion.md#q-082-同じ-id-の複数の端局へ送る系列のノンス) | LADR-016 |
| [Q-118](261219-porter-service-reorganization-discussion.md#q-118-送信のカウンターの上限で鍵を替える方式) | 送信のカウンターの上限で鍵を替える方式 | 解決済み | [Q-117](261219-porter-service-reorganization-discussion.md#q-117-送信のカウンターが上限に達したときの新しいセッション) | LADR-016 |
| [Q-119](261219-porter-service-reorganization-discussion.md#q-119-送出番号と鍵の世代のワイヤーの形) | 送出番号と鍵の世代のワイヤーの形 | 解決済み | [Q-117](261219-porter-service-reorganization-discussion.md#q-117-送信のカウンターが上限に達したときの新しいセッション) | LADR-016 |
| [Q-120](261219-porter-service-reorganization-discussion.md#q-120-鍵の世代を進める間隔) | 鍵の世代を進める間隔 | 解決済み | [Q-117](261219-porter-service-reorganization-discussion.md#q-117-送信のカウンターが上限に達したときの新しいセッション) | LADR-016 |
| [Q-121](261219-porter-service-reorganization-discussion.md#q-121-世代ごとの鍵の作り方) | 世代ごとの鍵の作り方 | 解決済み | [Q-117](261219-porter-service-reorganization-discussion.md#q-117-送信のカウンターが上限に達したときの新しいセッション) | LADR-016 |
| [Q-122](261219-porter-service-reorganization-discussion.md#q-122-送出番号の最終の上限に達したときの扱い) | 送出番号の最終の上限に達したときの扱い | 解決済み | [Q-117](261219-porter-service-reorganization-discussion.md#q-117-送信のカウンターが上限に達したときの新しいセッション) | LADR-016 |
| [Q-123](261219-porter-service-reorganization-discussion.md#q-123-認証に失敗したパケットの数の上限の扱い) | 認証に失敗したパケットの数の上限の扱い | 解決済み | [Q-117](261219-porter-service-reorganization-discussion.md#q-117-送信のカウンターが上限に達したときの新しいセッション) | LADR-016 |
| [Q-124](261219-porter-service-reorganization-discussion.md#q-124-送出番号の最終の上限での継続の方式) | 送出番号の最終の上限での継続の方式 | 解決済み | [Q-122](261219-porter-service-reorganization-discussion.md#q-122-送出番号の最終の上限に達したときの扱い) | LADR-016 |
| [Q-125](261219-porter-service-reorganization-discussion.md#q-125-認証の失敗として数える事象) | 認証の失敗として数える事象 | 解決済み | [Q-123](261219-porter-service-reorganization-discussion.md#q-123-認証に失敗したパケットの数の上限の扱い) | LADR-016 |
| [Q-126](261219-porter-service-reorganization-discussion.md#q-126-認証の失敗を数える単位) | 認証の失敗を数える単位 | 解決済み | [Q-123](261219-porter-service-reorganization-discussion.md#q-123-認証に失敗したパケットの数の上限の扱い) | LADR-016 |
| [Q-127](261219-porter-service-reorganization-discussion.md#q-127-鍵の世代が進んだときの失敗の数) | 鍵の世代が進んだときの失敗の数 | 解決済み | [Q-123](261219-porter-service-reorganization-discussion.md#q-123-認証に失敗したパケットの数の上限の扱い) | LADR-016 |
| [Q-128](261219-porter-service-reorganization-discussion.md#q-128-認証の失敗の数の基準の値) | 認証の失敗の数の基準の値 | 解決済み | [Q-123](261219-porter-service-reorganization-discussion.md#q-123-認証に失敗したパケットの数の上限の扱い) | LADR-016 |
| [Q-129](261219-porter-service-reorganization-discussion.md#q-129-同じ秘密を複数の受信局が持つ場合の基準の補正) | 同じ秘密を複数の受信局が持つ場合の基準の補正 | 解決済み | [Q-123](261219-porter-service-reorganization-discussion.md#q-123-認証に失敗したパケットの数の上限の扱い) | LADR-016 |
| [Q-130](261219-porter-service-reorganization-discussion.md#q-130-認証の失敗の数の警告) | 認証の失敗の数の警告 | 解決済み | [Q-123](261219-porter-service-reorganization-discussion.md#q-123-認証に失敗したパケットの数の上限の扱い) | LADR-016 |
| [Q-131](261219-porter-service-reorganization-discussion.md#q-131-認証の失敗の数による元の秘密の更新) | 認証の失敗の数による元の秘密の更新 | 解決済み | [Q-123](261219-porter-service-reorganization-discussion.md#q-123-認証に失敗したパケットの数の上限の扱い) | LADR-016 |
| [Q-132](261219-porter-service-reorganization-discussion.md#q-132-認証の失敗の数が基準を超えたときの処置) | 認証の失敗の数が基準を超えたときの処置 | 解決済み | [Q-123](261219-porter-service-reorganization-discussion.md#q-123-認証に失敗したパケットの数の上限の扱い) | LADR-016 |
| [Q-133](261219-porter-service-reorganization-discussion.md#q-133-受信を止める場合の局の数による補正) | 受信を止める場合の局の数による補正 | 解決済み | [Q-129](261219-porter-service-reorganization-discussion.md#q-129-同じ秘密を複数の受信局が持つ場合の基準の補正)、[Q-132](261219-porter-service-reorganization-discussion.md#q-132-認証の失敗の数が基準を超えたときの処置) | LADR-016 |
| [Q-134](261219-porter-service-reorganization-discussion.md#q-134-送出番号の上位-4-バイトの位置) | 送出番号の上位 4 バイトの位置 | 解決済み | 最終仕様の改訂 (LADR-016) | — |
| [Q-135](261219-porter-service-reorganization-discussion.md#q-135-事前共有鍵の導出の入力での世代の位置と幅) | 事前共有鍵の導出の入力での世代の位置と幅 | 解決済み | 最終仕様の改訂 (LADR-016) | — |
| [Q-136](261219-porter-service-reorganization-discussion.md#q-136-証明書方式とグループ鍵での世代の鍵の導出の入力) | 証明書方式とグループ鍵での世代の鍵の導出の入力 | 解決済み | 最終仕様の改訂 (LADR-016) | — |
| [Q-137](261219-porter-service-reorganization-discussion.md#q-137-group-以外の種別での局の数) | GROUP 以外の種別での局の数 | 解決済み | 最終仕様の改訂 (LADR-016) | — |
| [Q-138](261219-porter-service-reorganization-discussion.md#q-138-広い-cidr-の範囲で下がる基準の扱い) | 広い CIDR の範囲で下がる基準の扱い | 解決済み | 最終仕様の改訂 (LADR-016) | — |
| [Q-139](261219-porter-service-reorganization-discussion.md#q-139-事前共有鍵とグループ鍵で基準に達した後の送信) | 事前共有鍵とグループ鍵で基準に達した後の送信 | 解決済み | 最終仕様の改訂 (LADR-016) | — |
| [Q-140](261219-porter-service-reorganization-discussion.md#q-140-完全な番号の-128-ビットの上限) | 完全な番号の 128 ビットの上限 | 解決済み | 最終仕様の改訂 (LADR-016) | — |
| [Q-141](261219-porter-service-reorganization-discussion.md#q-141-一巡した後に初めて受信する局) | 一巡した後に初めて受信する局 | 解決済み | 最終仕様の改訂 (LADR-016) | — |
| [Q-142](261219-porter-service-reorganization-discussion.md#q-142-連続した送出番号と境界を両立するヘッダーの配置) | 連続した送出番号と境界を両立するヘッダーの配置 | 解決済み | Q-134 の補足 | LADR-016 |
| [Q-143](261219-porter-service-reorganization-discussion.md#q-143-個別切断した固定の相手と記録の期限の後に再び接続するか) | 個別切断した固定の相手と、記録の期限の後に再び接続するか | 回答済み | フェーズ 3 の実装 (4.1.5) | LADR-018 (Q-145) |
| [Q-144](261219-porter-service-reorganization-discussion.md#q-144-自局が分からない設定ファイルの検証での-max_peers-の数え方) | 自局が分からない設定ファイルの検証での max_peers の数え方 | 解決済み | フェーズ 3 の実装 (4.1.5) | LADR-017 |
| [Q-145](261219-porter-service-reorganization-discussion.md#q-145-group-の個別切断の後に再び接続するか) | GROUP の個別切断の後に再び接続するか | 解決済み | Q-143 の補足 | LADR-018 |
| [Q-146](261219-porter-service-reorganization-discussion.md#q-146-まだ一度も受信していない固定の相手を個別切断したときの戻り値) | まだ一度も受信していない固定の相手を個別切断したときの戻り値 | 解決済み | Q-145 | LADR-018 |
| [Q-147](261219-porter-service-reorganization-discussion.md#q-147-切断の記録の期限の後に古い-data-を再送される危険を防ぐか) | 切断の記録の期限の後に、古い DATA を再送される危険を防ぐか | 解決済み | Q-111、Q-145 | LADR-018 |
| [Q-148](261219-porter-service-reorganization-discussion.md#q-148-ac-21-の-2-台間の確認で2-経路の場面をどの構成で判定するか) | AC-21 の 2 台間の確認で、2 経路の場面をどの構成で判定するか | 解決済み | フェーズ 3 の受入 | LADR-019 |
| [Q-149](261219-porter-service-reorganization-discussion.md#q-149-分割したメッセージの末尾だけが届いたことを見分ける方法) | 分割したメッセージの末尾だけが届いたことを見分ける方法 | 解決済み | フェーズ 3 の 2 台間の確認 | LADR-020 |
| [Q-150](261219-porter-service-reorganization-discussion.md#q-150-既定の最大ペイロード長を-mtu-に収まる値にするか) | 既定の最大ペイロード長を MTU に収まる値にするか | 解決済み | 同上 | LADR-021 |
| [Q-151](261219-porter-service-reorganization-discussion.md#q-151-送るパケットの大きさを-os-の-mtu-に合わせて決めるか) | 送るパケットの大きさを OS の MTU に合わせて決めるか | 解決済み | Q-150 の補足 | LADR-021 |
| [Q-152](261219-porter-service-reorganization-discussion.md#q-152-mtu-より大きい-max_payload-を明示した場合の扱い) | MTU より大きい max_payload を明示した場合の扱い | 解決済み | Q-151 | LADR-021 |
| [Q-153](261219-porter-service-reorganization-discussion.md#q-153-受け取れる大きさを相手へ知らせる場所) | 受け取れる大きさを相手へ知らせる場所 | 解決済み | Q-151 | LADR-021 |
| [Q-154](261219-porter-service-reorganization-discussion.md#q-154-data-の送信中にも-ping-を出すか) | DATA の送信中にも PING を出すか | 解決済み | Q-151 | LADR-021 |
| [Q-155](261219-porter-service-reorganization-discussion.md#q-155-相手の値が分からない構成で大きい-max_payload-を使うか) | 相手の値が分からない構成で大きい max_payload を使うか | 解決済み | Q-151 | LADR-021 |
| [Q-156](261219-porter-service-reorganization-discussion.md#q-156-max_payload-を省略したときに自動で広げる上限) | max_payload を省略したときに自動で広げる上限 | 解決済み | Q-151 | LADR-021 |
| [Q-157](261219-porter-service-reorganization-discussion.md#q-157-証明書方式の-raw-の-group-で期限切れの後も送り続けるか) | 証明書方式の RAW の GROUP で期限切れの後も送り続けるか | 解決済み | 最終仕様のレビュー | LADR-022 |
| [Q-158](261219-porter-service-reorganization-discussion.md#q-158-unicast_raw_group-の個別切断を残すか) | unicast_raw_group の個別切断を残すか | 解決済み | 最終仕様のレビュー | LADR-018 |
| [Q-159](261219-porter-service-reorganization-discussion.md#q-159-切断の記録を時間で忘れるか) | 切断の記録を時間で忘れるか | 解決済み | 最終仕様のレビュー | LADR-018 |
| [Q-160](261219-porter-service-reorganization-discussion.md#q-160-raw-の-group-で送る大きさを決める材料) | RAW の GROUP で送る大きさを決める材料 | 解決済み | Q-151、対話の指摘 | LADR-021 |
| [Q-161](261219-porter-service-reorganization-discussion.md#q-161-片方向の-raw-でも送信中に-ping-を出すか) | 片方向の RAW でも送信中に PING を出すか | 解決済み | 実装の計画 | LADR-021 |
| [Q-162](261219-porter-service-reorganization-discussion.md#q-162-小さい受信者が去った後に送る大きさを戻すか) | 小さい受信者が去った後に送る大きさを戻すか | 解決済み | 実装の計画 | LADR-021 |
| [Q-163](261219-porter-service-reorganization-discussion.md#q-163-証明書方式で鍵を確立できない小さい-max_payload-の扱い) | 証明書方式で鍵を確立できない小さい max_payload の扱い | 解決済み | 実装の計画 | LADR-021 |
| [Q-164](261219-porter-service-reorganization-discussion.md#q-164-raw-の追い越しへの待ち合わせを既定で有効にするか) | RAW の追い越しへの待ち合わせを既定で有効にするか | 解決済み | Q-161 の補足 | LADR-024 |
| [Q-165](261219-porter-service-reorganization-discussion.md#q-165-待っても欠番が届かないときに待たせていたデータを渡すか) | 待っても欠番が届かないときに待たせていたデータを渡すか | 解決済み | Q-161 の補足 | LADR-024 |
| [Q-166](261219-porter-service-reorganization-discussion.md#q-166-最後のデータが届かないまま終了の知らせが届いたときに待つ長さ) | 最後のデータが届かないまま終了の知らせが届いたときに待つ長さ | 解決済み | Q-164、Q-167 | LADR-024 |
| [Q-167](261219-porter-service-reorganization-discussion.md#q-167-最後のデータが失われたことを利用側へ知らせるか) | 最後のデータが失われたことを利用側へ知らせるか | 解決済み | Q-165、Q-166 | LADR-024 |
| [Q-168](261219-porter-service-reorganization-discussion.md#q-168-1-対-1-の種別で相手の再起動を利用側へ通知するか) | 1 対 1 の種別で相手の再起動を利用側へ通知するか | 解決済み | Q-165、Q-167 | LADR-025 |
| [Q-169](261219-porter-service-reorganization-discussion.md#q-169-max_message_size-を超える-1-パケットのメッセージを受け取ったときの扱い) | max_message_size を超える 1 パケットのメッセージを受け取ったときの扱い | 解決済み | Q-160、Q-163 | LADR-021 |
| [Q-170](261219-porter-service-reorganization-discussion.md#q-170-相手に合わせて縮めたときの余りの詰め方) | 相手に合わせて縮めたときの、余りの詰め方 | 解決済み | Q-153、Q-169 | LADR-021 |
| [Q-171](261219-porter-service-reorganization-discussion.md#q-171-開けない経路を残す先) | 開けない経路を残す先 | 解決済み | なし | LADR-026 |

## 対象成果物と合意版

最終仕様の設計書: `261219-porter-service-reorganization-design.md`

検討用 Markdown の合意版 (第 1 ゲート): 版 28

最終仕様の合意版 (第 2 ゲート): 承認済み (2026-12-21 06:54 に改訂版を再承認)

更新予定の成果物: porter の製品のコード (`prod/include/`、`prod/libsrc/`)、テスト (`test/`)、文書 (`docs/` の `config.md`、`api.md`、`protocol.md`、GROUP のシーケンスの文書、新しい `sizing.md` ほか)、cplat の HKDF と mock_cplat (LADR-010)。範囲はフェーズ 1 から 3 (`unicast_raw_group` まで) と、全種別の事前共有鍵のセッション鍵 (LADR-002、LADR-010)

受入条件: 最終仕様の「検証の方法と受入条件」の AC-01 から AC-21 (AC-14 を除く 20 件。AC-14 と AC-22 から AC-27 は後続の案件)

## 経緯

| 日時 (JST) | 出来事 | 内容・参照先 |
| --- | --- | --- |
| 2026-12-19 10:50 | 案件の開始 | ユーザーの指示で、対策元の残課題一覧 `261218-porter-service-reorganization-backlog.md` の継続案件として開始しました。事前検討の 2 文書をコミットしました (ルート 5475d05b)。全体管理文書を作成し、確認項目の作成を Fable のサブエージェントに委譲しました |
| 2026-12-19 11:00 | 検討用 Markdown の版 1 の作成 | Fable のサブエージェントが、事前検討の 2 文書とソースから、質問 [Q-001](261219-porter-service-reorganization-discussion.md#q-001-リポジトリの外の利用者の有無) から [Q-039](261219-porter-service-reorganization-discussion.md#q-039-受け入れ条件の出どころ) を作りました。Q の間のリンク 155 か所がすべて見出しに対応することを確かめました。回答を依頼しました |
| 2026-12-19 12:30 | 版 1 の一部の回答の反映と版 2 の作成 | [Q-001](261219-porter-service-reorganization-discussion.md#q-001-リポジトリの外の利用者の有無) から [Q-020](261219-porter-service-reorganization-discussion.md#q-020-マルチキャストとブロードキャストの-group-の参加者の列挙) の回答を反映し、Q-019 以外を解決済みにしました。簡易 ADR を作成しました (LADR-001 から LADR-007)。Q-019 の補足の提案 (メンバーのアドレスに CIDR を許す) と Q-014、Q-020 の補足から一意に決まらない点を、[Q-040](261219-porter-service-reorganization-discussion.md#q-040-cidr-を書いたメンバーの意味) から [Q-046](261219-porter-service-reorganization-discussion.md#q-046-マルチキャストとブロードキャストの-group-の名簿の中身) として追加しました (版 2) |
| 2026-12-19 12:41 | 版 2 の一部の回答の反映と版 3 の作成 | [Q-040](261219-porter-service-reorganization-discussion.md#q-040-cidr-を書いたメンバーの意味) (B) と [Q-041](261219-porter-service-reorganization-discussion.md#q-041-cidr-のメンバーの実際のアドレスの知り方) (A) の回答を反映し、LADR-005 と LADR-006 を更新しました。B では相手のアドレスが ID から計算で決まるため、[Q-042](261219-porter-service-reorganization-discussion.md#q-042-アドレスが分かる前の-cidr-のメンバーへの送信) と [Q-043](261219-porter-service-reorganization-discussion.md#q-043-アドレスが分かる前の相手への個別送信の戻り値) を取り下げました。B を実現する制約 (ID の書き方、経路の対応、状態の確保、全員送信と個別送信の対象) を、[Q-047](261219-porter-service-reorganization-discussion.md#q-047-範囲で書いたメンバーの-id-の書き方) から [Q-051](261219-porter-service-reorganization-discussion.md#q-051-まだ受信していない範囲のメンバーへの個別送信) として追加しました (版 3) |
| 2026-12-19 15:04 | 版 3 の一部の回答の反映と版 4 の作成 | [Q-021](261219-porter-service-reorganization-discussion.md#q-021-片方向の種別に渡した-peer_id-の扱い)、[Q-022](261219-porter-service-reorganization-discussion.md#q-022-共通宛先の-group-で個別送信を拒否する戻り値)、[Q-023](261219-porter-service-reorganization-discussion.md#q-023-非ブロッキングの全員送信で空きが足りない場合)、[Q-025](261219-porter-service-reorganization-discussion.md#q-025-片方向-raw-ユニキャストの送信役への通知)、[Q-026](261219-porter-service-reorganization-discussion.md#q-026-group-での個別切断の-api) の回答を反映し、解決済みにしました。LADR-008 を作成しました。Q-023 の補足 (サイジングの文書での案内) から、案内を書く文書を確かめる [Q-052](261219-porter-service-reorganization-discussion.md#q-052-サイジングの案内を書く文書) を追加しました (版 4) |
| 2026-12-19 15:58 | 版 4 の一部の回答の反映と版 5 の作成 | [Q-029](261219-porter-service-reorganization-discussion.md#q-029-片方向-tcp-の構造の載せ替え) から [Q-039](261219-porter-service-reorganization-discussion.md#q-039-受け入れ条件の出どころ) と [Q-044](261219-porter-service-reorganization-discussion.md#q-044-自局のメンバー-id-を自動で決める照合の規則) の回答を反映し、解決済みにしました。LADR-009 から LADR-011 を作成し、LADR-005 を更新しました。[Q-027](261219-porter-service-reorganization-discussion.md#q-027-ブロードキャスト-group-のソケット構成) は C (U-04 の結果を見てから決める) のため、未解決のまま確認の結果を待ちます。[Q-033](261219-porter-service-reorganization-discussion.md#q-033-設計の前に確かめる未確認点) の回答で決まった設計前の確認のうち、今できる読解 (U-08、U-09、U-13、U-14) と両 OS のソケットの動作 (U-02 から U-05) を codex に委譲しました。U-01 は cplat の mock の移行の後に行います |
| 2026-12-19 16:06 | 設計前の確認の結果の受領 | codex の読解 (U-08、U-09、U-13、U-14) と、WSL でのソケットの動作の確認 (U-02 から U-05) の結果を、対策元の残課題一覧の各課題の「着手前の調査」に記録しました。U-04 は、WSL では特定のアドレスに bind したソケットがブロードキャストを受信しませんでした。読解で見つかった設計の判断点は、Windows の結果とあわせて追加の Q にします。Windows での検証プログラムの実行を Windows 側のセッションに依頼しました |
| 2026-12-19 16:14 | 方針の転換を含む回答の反映と版 6 の作成 | [Q-045](261219-porter-service-reorganization-discussion.md#q-045-名簿のアドレスの範囲の重なり) と [Q-046](261219-porter-service-reorganization-discussion.md#q-046-マルチキャストとブロードキャストの-group-の名簿の中身) を解決済みにし、LADR-004 に反映しました。[Q-047](261219-porter-service-reorganization-discussion.md#q-047-範囲で書いたメンバーの-id-の書き方) の補足 (範囲に ID を 1 つだけ割り当て、ID と端局のアドレスの組でピアを区別し、受信の状態はオンデマンドで確保する) が、解決済みの Q-040 (B) と Q-015 (A) と食い違うため、Q-047 を未解決にし、転換を確かめる [Q-053](261219-porter-service-reorganization-discussion.md#q-053-範囲で書いたメンバーの-id-とピアの区別の方法の転換) を追加しました。前提がなくなった Q-048 から Q-051 を取り下げ、[Q-054](261219-porter-service-reorganization-discussion.md#q-054-端局の組で区別するピアの-peer_id) から [Q-058](261219-porter-service-reorganization-discussion.md#q-058-まだ受信していない端局と範囲への全員送信) に置き換えました (版 6) |
| 2026-12-19 16:16 | Windows のソケットの動作の確認の受領と Q-059 の追加 | Windows 側のセッションが、検証プログラム (U-02 から U-05) を Windows 11 で実行しました。結果を対策元の残課題一覧の BL-003 と BL-008 に記録しました。U-04 は、自局のアドレスに bind したソケットが、Windows ではブロードキャストを受信し、Linux (WSL) では受信しませんでした。この結果を添えて、Q-027 を再確認する [Q-059](261219-porter-service-reorganization-discussion.md#q-059-ブロードキャスト-group-の経路ごとのソケットの構成) を追加しました (版 6 に含む) |
| 2026-12-19 16:33 | 方針の転換の確定と版 7 の作成 | [Q-053](261219-porter-service-reorganization-discussion.md#q-053-範囲で書いたメンバーの-id-とピアの区別の方法の転換) の A (範囲には ID を 1 つだけ割り当て、ピアは ID と端局のアドレスの組で区別する) を受けて、Q-040 の決定を置き換え、[Q-019](261219-porter-service-reorganization-discussion.md#q-019-udp-ユニキャスト-group-の動的な加入) と [Q-047](261219-porter-service-reorganization-discussion.md#q-047-範囲で書いたメンバーの-id-の書き方) を解決済みにしました。[Q-054](261219-porter-service-reorganization-discussion.md#q-054-端局の組で区別するピアの-peer_id) の A (porter が端局ごとに `peer_id` を割り当てる) で Q-015 の決定を置き換えました。Q-054 の補足 (アドレスから `peer_id` を引く API、固定のメンバーは送受信なしに一意) を受けて、[Q-060](261219-porter-service-reorganization-discussion.md#q-060-送信先を指定するための-peer_id-の引き方) と [Q-061](261219-porter-service-reorganization-discussion.md#q-061-まだ受信していない範囲の端局のアドレスを指定した場合) を追加しました。LADR-005 を書き直しました (版 7) |
| 2026-12-19 16:44 | U-01 の着手 | testfw の mock の後片付けの案件の cplat の mock の移行が両 OS で終わったため、試験記録の再実行 (U-01) を codex に委譲しました (`--dangerously-bypass-approvals-and-sandbox` で起動)。porter の mock の移行 (同じ案件の 4.4) は、U-01 の後に始めます |
| 2026-12-19 16:48 | U-01 の結果の受領 | codex が試験記録の手順を 5 回再実行しました。5 回とも A2 が通知されず、GDB で、B のセッションを採用した後に A2 を旧セッションとして破棄したことを確かめました (見立てと一致)。ただし、この破棄は通信記録に残りませんでした。結果を対策元の BL-002 に記録し、記録に残らない点を、この案件の残課題一覧 (`261219-porter-service-reorganization-backlog.md`) の BL-001 として作成しました |
| 2026-12-19 17:16 | 対話のご意見の受領と版 8 の作成 | 対話で「範囲をブロードキャストの MEMBER に指定するのは不自然ではない。ブロードキャストの GROUP は同一セグメント内の同報で、相手は匿名のようにとらえている」とのご意見を受けました。範囲の指定は Q-046 の決定と一致します。範囲に自局が含まれると Q-017 の照合 (メンバー ID) で他局のデータも捨てる点を Q-062 で、利用側に送信者を見せるかを Q-063 で確かめます (版 8) |
| 2026-12-19 17:27 | Q-062 と Q-063 の回答の検証と版 9 の作成 | Q-063 は A を選択し、解決済みとして LADR-008 に反映しました。Q-062 は B を選択し、補足はセッションでの照合を支持する内容のため未解決とし、Q-064 で照合の鍵を確かめます。対話で、RAW の GROUP でも遅れて届いたデータの破棄と追い越しの補正のために送信者ごとの通番の管理が要り、RAW でない GROUP では再送を含めて送信者ごとの管理が要る、との理解を受けました (版 9) |
| 2026-12-19 17:59 | Q-064 の回答の検証と版 10 の作成 | Q-064 は A (セッションで照合する) を選択し、Q-062 とあわせて解決済みにして、LADR-006 の自局から戻ったデータの照合を改めました (版 10) |
| 2026-12-19 18:23 | 回答の検証と版 11 の作成 | Q-028、Q-052、Q-055、Q-056、Q-057 は推奨の A を選択し、解決済みにして、LADR-005 (ピアの区別をメンバー ID とセッションの組に変更)、LADR-008 (`docs/sizing.md`)、新しい LADR-012 (接続と受信の状態の資源) に反映しました。Q-024 は C (相手ごとの結果) を選択し、補足で送信 API の省略できる出力の引数が示されたため、未解決とし、置き場所 (Q-065)、形と領域 (Q-066)、戻り値 (Q-067) を確かめます。Q-057 の読み替えで、範囲の端局が再起動した場合の扱いを Q-068 で確かめます (版 11) |
| 2026-12-19 19:06 | 回答の検証と版 12 の作成 | Q-058 から Q-061 と Q-065 から Q-068 は、すべて推奨を選択しました。Q-068 の補足 (どの経路のアドレスでもセッションを特定できること) は選択と一致します。あわせて Q-024 (Q-065 から Q-067 で確定) と Q-027 (Q-059 で確定) を解決済みにし、LADR-005、LADR-008、LADR-012 に反映しました。未回答と未解決の Q はなくなりました (版 12) |
| 2026-12-19 19:09 | 判断点の Q 化と版 13 の作成 | 版 12 までの全 Q が解決済みであることを確かめました。設計前の確認の U-09 (死活監視と通知)、U-14 (経路の優先グループ)、U-08 (証明書方式の鍵とノンス) で、設計で判断が要る点として挙がったもののうち、これまでの回答で決まっていないものを、Q-069 から Q-079 として追加しました (版 13)。U-14 の「全員送信の一部の不達の戻り値」は Q-065 から Q-067 で、U-09 の「再起動の旧セッションの扱い」は Q-068 で決まっているため、Q にしていません |
| 2026-12-19 19:13 | 対話の指摘の反映と版 14 の作成 | ユーザーから「Q-058 の前提のプロトコルを明記したほうがよい。broadcast と multicast は対象外」との指摘を受けました。Q-058 の History と LADR-008 で、対象をユニキャストの GROUP (`unicast_group` と `unicast_raw_group`) と明記しました。明記の際に、`tcp_group` で範囲の端局との接続の規則が決まっていないことが分かったため、Q-080 を追加しました (版 14) |
| 2026-12-19 19:33 | 回答の検証と版 15 の作成 | Q-069 から Q-080 は、すべて推奨を選択しました。補足 (Q-071、Q-072、Q-073、Q-077、Q-080) は、いずれも選択と一致します。Q-077 の補足の問い (省略したメンバーは従来どおり CA の検証だけでよいか) は、そのとおりと Assessment に記録しました。LADR-008、LADR-010、LADR-012 を更新し、LADR-013 (経路の選択) を作成しました。未回答と未解決の Q はなくなりました (版 15) |
| 2026-12-19 19:34 | 第 1 ゲートの通過 | Q-001 から Q-080 が解決済みか取り下げであること、6 観点が確認済みであること、LADR-001 から LADR-013 が解決済みの Q の最終回答と一致することを確かめ、版 15 を合意版として第 1 ゲートを通過しました |
| 2026-12-19 19:34 | 最終仕様の作成の着手 | 最終仕様 (`261219-porter-service-reorganization-design.md`) の下書きを GPT-6.3-Astra に委譲しました (`--dangerously-bypass-approvals-and-sandbox` で起動)。まとめ役が簡易 ADR と照合して仕上げます |
| 2026-12-19 19:43 | 最終仕様の下書きの受領と照合 | GPT-6.3-Astra から最終仕様の下書き (326 行、受入条件 21 件と後続 6 件) を受け取りました。下書きの報告と照合で、簡易 ADR で決まっていない点が 3 つ見つかったため、第 1 ゲートに戻り、Q-081 (RAW でない unicast_group の全員送信の対象)、Q-082 (同じ ID の複数の端局へ送る系列のノンス)、Q-083 (移行の間の通信種別の番号) を追加しました。あわせて、エージェントが Q-058 の History と LADR-008 で対象に `unicast_group` を含めた記載の誤りを直しました。報告のほかの指摘は、決定から一意に導けるため、最終仕様の仕上げで扱います (版 16) |
| 2026-12-19 19:48 | 回答の検証と第 1 ゲートの再通過 | Q-081 から Q-083 は、すべて推奨の A を選択しました。LADR-003、LADR-008、LADR-010 に反映し、版 17 を合意版として第 1 ゲートを通り直しました。最終仕様の下書きの仕上げを再開しました |
| 2026-12-19 19:50 | 最終仕様の仕上げと第 2 ゲートの提示 | 下書きを簡易 ADR と照合して仕上げました。Q-081 から Q-083 の決定 (通常の UDP ユニキャストの全員送信は接続済みの相手だけ、カウンターをセッションで 1 つ、移行の間の番号) を反映し、範囲のメンバーの送信元の照合 (範囲に含まれることを確かめる)、全員の鍵が未確立の場合の戻り値 (最初の失敗のコード)、RAW は常にブロッキングのため AC-14 を後続の案件へ移すことを書きました。経緯の記述を前提の事実に書き直し、承認を依頼しました |
| 2026-12-19 20:31 | 最終仕様の Fable による検証の依頼 | ユーザーから、最終仕様が Fable で検証されていなければ、決定事項が矛盾なく全量盛り込まれていることを Fable で確かめるよう指示を受けました。未検証だったため、Fable のサブエージェントに、LADR-001 から LADR-013、解決済みの Q の最終回答、アドバイザリの確定仕様との照合を依頼しました (読み取りだけ) |
| 2026-12-19 20:41 | Fable の検証結果の受領と版 18 の作成 | Fable から、決定と最終仕様の対応表と指摘 (高 3 件、中 10 件、低 9 件) を受け取りました。決定と正面から矛盾する記述はありませんでした。決定の組み合わせで動作が決まらない点を Q-084 から Q-091 として追加しました。LADR-005 に Q-068 の選択肢 A の内容 (セッションの更新で切断と接続を通知) を書き足し、LADR-006 の範囲のメンバーの照合の表現を直し、LADR-012 と LADR-013 に決定者と最終更新日を足しました。決定から導ける指摘 (bind するアドレス、cplat のインターフェイスの列挙、受信の検査の順序、シーケンスの文書の改名の時期、受入条件の表現など) は、回答の後に最終仕様へ反映します (版 18) |
| 2026-12-19 20:48 | 回答の検証と版 19 の作成 | Q-084 から Q-091 は、すべて推奨の A を選択しました。Q-086 の補足 (上限に達した場合のローテーションと、古い値が別の端局を指す危険の回避の検討) を受け、現行の採番の動作と上限に達するまでの時間を調べて、Q-092 で方式を確かめます。ほかの 7 件を解決済みにし、LADR-005、LADR-008、LADR-010、LADR-012 に反映しました (版 19) |
| 2026-12-19 20:54 | Q-092 の回答と値の洗い出しの着手 | Q-092 は推奨の A (`potr_peer_id` を 64 ビットにする) を選択し、LADR-005 に反映しました。補足の「porter の再利用関連の値で、ほかに問題になりそうなものはないか」の確認として、再利用、折り返し、使い回しされる値の洗い出しを GPT-6.3-Astra に委譲しました (読み取りだけ。`--dangerously-bypass-approvals-and-sandbox` で起動) (版 20) |
| 2026-12-19 21:01 | 値の洗い出しの結果の受領と版 21 の作成 | GPT-6.3-Astra の洗い出しを受け取り、主な指摘をソースで確かめました。決定が要る点を Q-093 から Q-097 として追加しました (共有のカウンターと再送攻撃の検出の窓、開始時刻の小さい新しいセッション、解放したセッションの遅れたパケット、アドレスの割り当て直し、切断の前に積んだ送信待ち)。セッションの更新で断片の結合の状態を消していない現行の不具合を BL-002 に記録しました。設計で扱えば足りる指摘 (期限のキャッシュの `peer_id` の詰め方、NACK の重複排除の初期化、受信者表と通信記録へのメンバー ID の追加など) は、最終仕様に反映します (版 21) |
| 2026-12-19 21:06 | 回答の検証、第 1 ゲートの再通過 | Q-093 から Q-097 は、すべて推奨の A を選択しました。Q-096 の補足 (HA 構成でのアドレスの持ち替え) を受け、`config.md` には禁止ではなく「持ち替えは同じ端局の再起動として扱う」と書くことにしました。LADR-005、LADR-008、LADR-010 に反映し、未解決の Q がなくなったため、第 1 ゲートを再通過しました (合意版 22)。WBS 3.3 を、3.3 から 3.5 (反映、再検証、承認) に分け直しました |
| 2026-12-19 21:09 | 最終仕様の改訂と Fable による再検証の依頼 | 最終仕様に、Q-084 から Q-097 の決定、Fable の指摘 (受信の検査の順序、ピアの寿命の表、種別ごとの鍵の導出の表、bind するアドレス、cplat のインターフェイスの列挙、シーケンスの文書の改名の時期、PING の送り方、受入条件の表現など)、値の洗い出しの指摘 (`peer_id` を 32 ビットに詰めないこと、受信者表と通信記録のメンバー ID など) を反映しました。改訂した最終仕様の再検証を Fable に依頼しました |
| 2026-12-19 21:18 | 再検証の結果の受領と版 23 の作成 | Fable の再検証では、Q-084 から Q-097 はすべて最終仕様に反映済みで、前回の指摘も反映済みでした。決定の組み合わせで動作が決まらない点を Q-098 から Q-102 として追加しました (RAW の欠番と満杯の切断、解放したセッションの記録の対象と期限、固定の相手の個別切断と FIN、ほかの GROUP の証明書方式の範囲、FIN の後の持ち替え)。LADR-010 の、後の決定で置き換わった記載を直しました。設計の案の追記と文言の修正で足りる指摘 (認証前の HANDSHAKE の検査の位置、AC-17 の境界、NIC の復帰、鍵の確立し直しの契機など) は、回答の後に反映します (版 23) |
| 2026-12-19 21:24 | 回答の検証、第 1 ゲートの再通過 | Q-098 から Q-102 は、すべて推奨の A を選択しました。Q-102 の補足は A の扱いと一致します。LADR-005 と LADR-010 に反映し (LADR-005 の解放したセッションの記録の決定も、対象と期限の決定に合わせて直しました)、未解決の Q がなくなったため第 1 ゲートを再通過しました (合意版 24) |
| 2026-12-19 21:28 | 最終仕様の再改訂と改訂部分の検証の依頼 | Q-098 から Q-102 の決定と、再検証の指摘 (認証前の HANDSHAKE の検査の位置と仮の状態からの移行、AC-17 の境界、NIC の復帰と範囲の自局アドレスの重複、鍵の確立し直しの契機、旧種別の役割の行、`POTR_CONFIG_ROLE_ALL`、固定のメンバーがない名簿、自動判定の戻り値、RAW の送信経路、制御の導出の宛先、AC-25 のフェーズごとの値、反映先の文書) を最終仕様に反映しました。改訂部分の検証を Fable に依頼しました |
| 2026-12-19 21:35 | 改訂部分の検証の結果の受領と版 25 の作成 | Fable の検証では、Q-098 から Q-102 は反映済みで、前回の指摘 17 件のうち 14 件が解消しました。決定が要る点を Q-103 から Q-107 として追加しました (証明書方式での記録の検査の時点と鍵の扱い、個別切断した相手への送信、範囲に入る自局のアドレスが 2 つ以上ある場合、未送信のデータを捨てる切断の範囲、期限切れで解放した端局の古いパケットの再送)。現行の維持で足りる点 (同じセッションでは再送攻撃の検出の窓を残す) と低の指摘 (固定の相手の既知のセッションを忘れる時点、記録の枠の限界、反映先の文書など) は最終仕様へ反映しました。ピアを作る時点の食い違い (証明書方式) は Q-103 の回答とあわせて直します (版 25) |
| 2026-12-19 22:20 | 回答の検証、第 1 ゲートの再通過 | Q-103 から Q-107 は、すべて推奨の A を選択しました (補足なし)。LADR-005、LADR-008、LADR-010、LADR-012 に反映し、未解決の Q がなくなったため第 1 ゲートを再通過しました (合意版 26) |
| 2026-12-19 22:21 | 最終仕様の改訂と改訂部分の検証の依頼 | Q-103 から Q-107 の決定 (証明書方式での記録の検査の時点と認識の時点、鍵の扱い、個別切断した相手に送らないこと、bind するアドレスの引数、未送信のデータを捨てる切断の範囲、期限切れの後の再送の対策) を最終仕様と受入条件 (AC-04、AC-11、AC-12、AC-18) に反映し、改訂部分の検証を Fable に依頼しました |
| 2026-12-19 22:27 | 改訂部分の検証の結果と追加の質問 | Fable の検証 (高 1、中 8、低 10) のうち、決定の趣旨から一意に直せる点 (期限切れの記録から作るピアの窓、個別切断した相手へのハンドシェイク、接続を通知する前のピア、記録の枠を捨てる順など) を最終仕様に反映しました。決定の要る 4 点を Q-108 から Q-111 として追加しました (版 27) |
| 2026-12-19 22:39 | 回答の検証、第 1 ゲートの再通過、最終仕様の改訂 | Q-108 から Q-111 は、すべて推奨の A を選択しました (補足なし)。LADR-008、LADR-010、LADR-012 に反映して第 1 ゲートを再通過し (合意版 28)、最終仕様と受入条件 (AC-04、AC-11、AC-12) を改訂しました。第 2 ゲートの承認を依頼します |
| 2026-12-19 22:45 | 第 2 ゲートの通過 | ユーザーが最終仕様を承認しました。委譲の順序は GPT-6.3-Astra (codex)、agy、kiro-cli、最後に Opus と Fable とし、Windows 側のセッションにも共有して進めます |
| 2026-12-20 06:45 | 実装の着手と検討用 Markdown の版 29 | テスト配置の整理の porter の 2 項目 (4.1、4.2) が Linux と Windows で成功したため、実装に着手しました。cplat の追加 (4.1.1) は、公開関数の形を最終仕様が定めていないため停止し、[Q-112](261219-porter-service-reorganization-discussion.md#q-112-cplat-の鍵導出-hkdf-の関数の形) と [Q-113](261219-porter-service-reorganization-discussion.md#q-113-cplat-の自局のインターフェイスのアドレスの列挙の関数の形) を追加しました。cplat の追加に依存しないフェーズ 1 (4.1.2) を、ユーザーの指示 (Windows の作業と並行して WSL で porter のコードを書く) に従って先に GPT-6.3-Astra に委譲しました |
| 2026-12-20 07:52 | 回答の検証と 4.1.1 の再開 (版 30) | Q-112 と Q-113 は、どちらも推奨の A を選択しました (補足なし)。LADR-014 を作成し、最終仕様に cplat に足す 2 つの関数の契約を書き足しました (回答の選択肢の内容をそのまま書いた追記で、ほかの節は変えていません)。4.1.1 を GPT-6.3-Astra に委譲しました |
| 2026-12-20 08:40 | 4.1.2 の Linux の局所検証の完了 | フェーズ 1 の置き換えが終わり、Linux の局所テスト 703 件が成功しました。4.1.1 の作業者がコードを書く段階で `mock_cplat.h` を変えたため、porter の traceRecorderTest だけ古い mock のライブラリと合わず、変更前のヘッダーで確かめました (委譲の指示で、make の前の待ちだけを求め、ヘッダーの書き換えの時期を縛らなかったため)。porter 全体の回帰 (4.1.3) は、4.1.1 で cplat と mock_cplat を作り直した後に、所要時間を示して確認を取ります |
| 2026-12-20 09:43 | 4.1.1 の委譲の打ち切り | codex は実装とテストのコードを書き終えましたが、委譲の指示で make を -j1 に限っていたため、mock_cplat の作り直しに約 7 時間半かかる見込みになりました。codex を止め、残りのビルドとテストはまとめ役が並列で行います |
| 2026-12-20 11:00 | 4.1.1 のコミットと 4.1.3 の開始 | 4.1.1 をルート be9fe4ff でコミットしました。WSL で porter 全体の回帰を始め、Windows にも依頼しました |
| 2026-12-20 19:05 | 4.1.3 の完了 | WSL で traceRecorderTest を make clean から再実行し、21/21 件が成功した。4.1.1 と 4.1.2 の残りは CI (ルート 9b421f77 に含まれる) だけ |
| 2026-12-20 19:07 | 4.1.4 の開始 | フェーズ 2 の実装を agy に委譲した |
| 2026-12-20 22:13 | フェーズ 2 の実装の受領と検討用 Markdown の版 31 | agy の実装 (未コミット) を受け取った。最終仕様が定めていない 3 点を Q-114 から Q-116 として追加し、回答を依頼した。カウンターの上限の扱いは最終仕様との相違のため直す |
| 2026-12-20 22:22 | 回答の反映と検討用 Markdown の版 32 | Q-114 から Q-116 はいずれも A。LADR-015 に記録し、4.1.4 を再開した |
| 2026-12-20 22:27 | Q-117 の追加と検討用 Markdown の版 33 | まとめ役はカウンターの上限の扱いを最終仕様との相違とみなして実装を依頼したが、委譲先 (agy) の調査で、自動の更新には最終仕様から決まらない点が多いことが分かった (コードは変更なし)。解釈を Q-117 で確認する |
| 2026-12-20 22:38 | Q-117 の回答の反映と検討用 Markdown の版 34 | Q-117 は B (透過的にセッションを継続する)。LADR-016 に記録した。移り方の詳細を追加の Q で決める。4.1.4 はその回答まで 🚫 のまま |
| 2026-12-20 22:55 | 検討用 Markdown の版 35 | Q-117 の実現方式を、Claude のサブエージェントの下書きを Fable と GPT-6.3-Astra (codex) に独立に検討させて突き合わせ、Q-118 から Q-123 を追加した。AES-GCM の使用量の余裕 (2^23 パケット) により、鍵の更新は日常の処理になることが分かった。排他、送信中のデータ、TCP、受信役の制御パケット、窓と期限切れの記録の比較は、Q の回答の後に最終仕様の設計の案として示す |
| 2026-12-20 23:09 | Q-118 から Q-123 の回答の反映と検討用 Markdown の版 36 | Q-118 から Q-122 は推奨の A、Q-123 は A (推奨は B。認証の失敗の数の上限をこの案件で扱う)。LADR-016 を改めた。Q-123 の詳細を追加の Q で決める |
| 2026-12-20 23:14 | Q-124 の追加と検討用 Markdown の版 37 | Q-122 の「送信を止める」に対するユーザーの指摘 (送信が止まれば最終的に切断になるので、切断のほうがよい。TLS 1.3 も枯渇時は切断) を受け、切断の形を Q-124 で確認する |
| 2026-12-20 23:17 | Q-125 から Q-132 の追加と検討用 Markdown の版 38 | Q-123 の詳細を、Fable と GPT-6.3-Astra (codex) の独立した下書きを突き合わせて追加した。意見が分かれた Q-129 (複数の受信局での補正)、Q-131 (元の秘密の更新)、Q-132 (通知の時期) は、両者の推奨を Context に記載した |
| 2026-12-20 23:22 | Q-128 から Q-132 の作り直しと検討用 Markdown の版 39 | ユーザーの指示 (出来れば万が一でも切りたくないので、継続できる方法で検討して Q を再提示) を受け、完全に未回答の Q-128 から Q-132 を同じ Q-ID のまま作り直した。基準を受信を止める上限ではなく警告の基準とし、Q-132 の推奨を受信の継続に改めた |
| 2026-12-20 23:33 | Q-124 の作り直しと検討用 Markdown の版 40 | ユーザーの指示 (2^96 でも切断したくない) を受け、Q-122 に履歴を追記し、LADR-016 を改めた。完全に未回答の Q-124 を、2^96 で透過的に継続する方式の Q に作り直した |
| 2026-12-20 23:41 | Q-124 から Q-132 の回答の反映と検討用 Markdown の版 41 | Q-132 は B (推奨は A。補足: 攻撃を受けている場合は切断を許容して安全であるべき)。ほかは推奨のとおり。Q-129 は受信を続ける前提で選ばれたため未解決とし、Q-133 を追加した。LADR-016 を改めた |
| 2026-12-20 23:43 | Q-133 の回答と検討用 Markdown の版 42 | 対話で Q-133 は A (推奨)。Q-129 を解決済みにし、LADR-016 を改めた。Q-117 から Q-133 がすべて解決し、最終仕様の改訂に進む |
| 2026-12-20 23:55 | 最終仕様の改訂と Q-134 から Q-141 の追加 (検討用 Markdown の版 43) | Fable が LADR-016 に合わせて最終仕様を改訂し、残課題 BL-003 (グループの受信者の出入りでの鍵の配り直し) を追記した。回答から一意に決まらない 8 点を Q-134 から Q-141 にした。プロトコル版は、最終仕様の「版 5 からの更新は 1 回だけ」により 6 のままとした。第 2 ゲートの再承認は、回答の反映後に求める |
| 2026-12-21 06:45 | 回答の反映と検討用 Markdown の版 44 | 対話で Q-134 から Q-141 に回答を受けた。Q-134 は B に「パディングを入れ後続メンバーが境界に合うように」の補足があり、具体的な配置を Q-142 で確かめて A (member_id を 40、session_tv_nsec を 88 へ移し 96 バイトを保つ) とした。ほかは推奨のとおり。LADR-016 と最終仕様 (ヘッダーの表、HKDF の info、局の数、2^36 の下限、送信の停止、2^128、一巡の後の受信) を改訂し、第 2 ゲートの再承認を依頼する |
| 2026-12-21 06:54 | 第 2 ゲートの再承認 | ユーザーが対話で、改訂した最終仕様 (検討用 Markdown の版 44 の回答を反映) を承認した (「承認します」)。4.1.4 を再開する |
| 2026-12-21 08:33 | agy の実装の受領と最終仕様の記載の誤りの訂正 | agy が改訂後の仕様の実装を終えた (13 ディレクトリが成功、内容のある .warn なし)。証明書方式とグループ鍵の info が、ラベル、版、世代だけの 42 バイトと 43 バイトになっていた。原因は、最終仕様の該当の文が Q-136 の回答 (A: 事前共有鍵と同じ形でラベルだけ替える) の前の記載のまま残っていたこと (まとめ役の改訂の漏れ)。最終仕様の文を Q-136 の A のとおりに直し (相手ごとの秘密は 79 バイト、グループ鍵は 80 バイト)、agy に実装の修正を依頼する |
| 2026-12-21 09:19 | info の修正の受領と porter 全体の回帰の開始 | agy が証明書方式とグループ鍵の info を 79 バイトと 80 バイトに直し、3 方式の導出を共通にした。packetSealTest など 9 ディレクトリの make test が成功し、内容のある .warn なし。ol-container に知らせてから、app/porter 全体の make と make test を始めた |
| 2026-12-21 09:21 | porter 全体の回帰の中断 | app/porter の make が porter-bench.cc のコンパイルで止まった (open と送信の呼び出しがフェーズ 2 の公開 API に追従していない。-Wpadded の警告 2 件)。コマンドの追従と porter 全体のビルドを agy に依頼した。回帰は、その後にやり直す |
| 2026-12-21 11:13 | porter 全体の回帰の結果と修正の依頼 | agy がコマンドとテストを新しい API に追従させ、app/porter の make が成功した (内容のある .warn なし)。porter 全体の回帰 (09:53〜11:12) は make が成功、make test は 4 ディレクトリの 19 件が失敗した (TCP の複数経路の暗号化の 4 件、流量制御の幅の 14 件、受信の報告の暗号化の 1 件)。agy に原因の特定と修正を依頼した。ol-container に終わりを知らせた |
| 2026-12-21 11:41 | 回帰の失敗の修正の受領と公開文書の修正の依頼 | agy が 19 件の失敗を直した (どれもテストが旧仕様のままだった。生の鍵での封緘と開封、88 バイトのヘッダーを前提とした流量制御の幅の期待値)。3 ディレクトリの make test が成功した (235 件)。公開文書 5 件に 88 バイトのヘッダーを前提とした式と数値が残っていたため、porter-bench の peer_id の表示の切り捨てとあわせて agy に修正を依頼した |
| 2026-12-21 12:38 | フェーズ 2 のコミットと CI の起動 | ユーザーの提案 (CI の枠が空いていれば push する) を受け、ローカルの 3 回目の回帰と並行して、フェーズ 2 の変更をコミットして push した (porter 6df2db1、ルート bc6aa3c6)。agy の公開文書の修正と porter-bench の表示の修正、architecture.md の窓の大きさの訂正 (256 から 4,096) を含む。テストのディレクトリに引き込まれたリンク 2 つは生成物のためコミットしない |
| 2026-12-21 13:18 | porter 全体の回帰の成功 | 3 回目の回帰 (11:48〜13:17) で、app/porter の make と make test がともに成功した (失敗 0 件、内容のある .warn なし)。certificateTest の .gitignore が新しいソースのリンクを含んでいなかったため作り直してコミットし、makefw の原因を残課題 BL-004 に記録した。Windows での確認は、CI の Windows のジョブの結果と、Windows 側のセッションの G1 の観察の後に頼む |
| 2026-12-21 16:41 | CI の結果と Doxygen の警告の修正 | CI (実行 50722487550) は windows-script だけが失敗した (ツールの準備の Doxygen のダウンロードが止まった一過性の失敗。テストは未実行)。ほかのジョブは成功した。警告のまとめに docs-warns が 1 件あり、内部の api_service_open_validated() の Doxygen に member_id、bind_addrs、bind_addr_count の @param がなかったため加えた。この修正と資格の API の整理の案件をまとめて CI を起動し、windows-script もそこで確かめる |
| 2026-12-21 23:00 | フェーズ 2 の完了 | CI (実行 50753398002) が成功し、docs-warns の警告は porter の分がないことを確かめた。4.1.4 を完了とし、フェーズ 3 (4.1.5) の準備に進む |
| 2026-12-21 23:13 | フェーズ 3 の委譲 | フェーズ 3 (`unicast_raw_group` の送受信、通知、認証と暗号化) の実装を agy (`--dangerously-skip-permissions`) に委譲した。最終仕様の該当の節と受入条件を正本とし、Git の書き込みと porter 全体の make を禁じた |
| 2026-12-22 07:04 | フェーズ 3 の実装の照合と検討用 Markdown の版 45 | agy の実装 (未コミット。24 ディレクトリの 482 件が成功と報告) を、Opus 5.6 xhigh が最終仕様と照合し、再現プログラムで高 7 件、中 7 件の不具合を確かめた (2 経路での二重の配信、欠番の後の不通、証明書方式の鍵の食い違いと接続の遅れ、期限の不適用、直接登録した証明書での名前の照合の省略、古いパケットの再送による受信の破損など)。二重の配信は、既存の `unicast_raw` にもある。ユーザーの指示で委譲の割り当てを Claude Code の Sonnet 5.6 と Opus 5.6 に変え、回答に依存しない修正を Opus 5.6 xhigh に委譲した。最終仕様から決まらない 2 点を Q-143 と Q-144 で確認する |
| 2026-12-22 07:12 | 機能仕様への追記 | Opus 5.6 medium が、機能仕様の 11 文書に `unicast_raw_group` の要件 48 件を追記した (未コミット。`check_functional_spec.py` は OK)。通信記録に相手のメンバー ID と破棄の理由が入っていない疑いが見つかり、修正の担当に加えた。既存の種別の文書の食い違いを、残課題一覧の BL-005 に記録した |
| 2026-12-22 07:20 | Q-143 と Q-144 の回答と検討用 Markdown の版 46 | Q-144 は A (LADR-017)。Q-143 は「その他」で、既存の種別は切断の後も要求があれば再び接続する動作で一貫しているはず、という指摘があった。調べた結果は指摘のとおりで、GROUP の「新しいセッションまで戻らない」動作は設計で加わったものだった。GROUP の個別切断の全体の意味を Q-145 で確認する |
| 2026-12-22 07:27 | Q-145 の回答と最終仕様の改訂 | ユーザーが A を記入した。GROUP の個別切断は監視の期限の後に自動で戻る操作とし (LADR-018)、最終仕様の該当の箇所と受入条件 AC-11、AC-18、`max_peers` の数え方 (LADR-017) を改訂した。補足の「閉塞」「閉塞解除」と接続用の API を、残課題一覧の BL-006 に要件として記録した。実装と文書の修正を、それぞれの担当に伝えた |
| 2026-12-22 09:42 | フェーズ 3 の不具合の修正と検討用 Markdown の版 48 | Opus 5.6 xhigh が、照合で見つけた高 7 件、中 6 件と低の指摘、個別切断の変更、通信記録の対応を実装した。関係する単体テスト 34 ディレクトリの 803 件と結合テスト 90 件が成功し、再現プログラムで修正の前後を確かめた (未コミット)。`multicast_raw` と `broadcast_raw` にも同じ複製の不具合があり、機能仕様から決まるため続けて直す。範囲の端局どうしを相手として扱う点も、最終仕様に反するため直す。決まらない 2 点を Q-146 と Q-147 で確認する |
| 2026-12-22 10:32 | フェーズ 3 のコミット | `unicast_raw_group` の実装、テスト、文書をコミットした (porter 1b1e06f、ルート 518f8e73)。まとめ役が主要な 5 ディレクトリの 97 件を再実行して成功を確かめた。RAW の 4 種の複製の破棄と、範囲の端局どうしの扱いも直した。既存の 7 種別の PING による待機の取り消しは、残課題一覧の BL-007 に記録した。Windows のホストのテストを頼み、CI は実行中の回が終わりしだい起動する。残りは Q-146 と Q-147 の回答の反映と、2 台間の確認 |
| 2026-12-22 11:50 | フェーズ 3 の Windows のホストでの確認 | Windows 側のセッションが、porter b9d0e55 をビルドし、23 ディレクトリのテストを実行した。MSVC の警告はなく、`unicastRawGroupTest` を除いて成功した。`unicastRawGroupTest` の 15 件は、テストが使う自局のアドレスどうしが Windows では届かないための失敗で、テストの修正を Opus 5.6 xhigh に頼んだ。起動していない局があっても受信は妨げられず (欠落 0)、アドレスの列挙による遅れは最大 5.5 ミリ秒だった。送信の失敗が診断ログに出ない点を、残課題一覧の BL-008 に記録した |
| 2026-12-22 12:37 | Windows のテストの成功と CI の再起動 | `unicastRawGroupTest` を、実行環境のアドレスに頼らないように直した (porter 00dd6c6)。Windows の 3 台 (ホストと検証機 2 台) で計 10 回実行し、毎回 25 件が成功した。前の CI は直す前のテストを含むため、直した版で起動し直した |
| 2026-12-22 13:05 | 2 台間の確認の準備と検討用 Markdown の版 49 | `unicast_raw_group` の 2 台間の確認のプログラムと手順を用意し、WSL の仮想ネットワークで 19 場面が合格した。WSL と物理ホストの間では 2 経路を試せないため、判定の構成を Q-148 で確認する |
| 2026-12-22 13:59 | 検証機の 2 台間の確認と検討用 Markdown の版 50 | cmk-lab1 と cmk-lab3 で 16 場面を 2 回ずつ実行し、2 経路の 3 場面を含む 10 場面が合格、`basic` の 6 場面が 5,000 バイトの送信で不合格だった。原因は、既定の `max_payload` で起きる IP の断片の追い越しで、1,376 にすると 6 場面とも合格した。あわせて、分割したメッセージの末尾だけを正しいデータとして通知する不具合が見つかった。Q-149 と Q-150 で扱いを確認する |
| 2026-12-22 16:40 | フェーズ 3 の CI の成功 | 実行 50964736559 (ルート 986154df) は、Linux の 3 版と Windows の全ジョブが成功した。`docs-warns` に、フェーズ 3 で加えた 2 つの関数の宣言と定義で型の書き方が違うことによる警告が 4 件あり、定義を宣言に合わせた |
| 2026-12-22 19:33 | Q-146 から Q-150 の回答と検討用 Markdown の版 51 | すべて A。Q-146 と Q-147 は LADR-018、Q-148 は LADR-019、Q-149 は LADR-020 に記録し、最終仕様に反映した。Q-150 は、OS から取得した全経路の MTU の最小値を採るという対話の補足があったため未解決とし、方式を Q-151、明示した値の扱いを Q-152 で確認する |
| 2026-12-22 19:36 | WSL と物理ホストの間の確認 | 1 経路の 13 場面のうち 7 場面が合格し、`basic` の 6 場面は、検証機と同じ 5,000 バイトの送信だけが不合格だった。`max_payload` を 1,376 にすると、6 場面とも合格した。ユーザーの承認を得て加えたファイアウォールの一時的な許可は、確認の後に消した。Q-149 と MTU の対応を実装した後に、既定の設定でやり直す |
| 2026-12-22 19:43 | Q-151 と Q-152 の回答と検討用 Markdown の版 52 | Q-151 は D。接続の交渉か PING で両端の MTU の最小値を交換し、両端の最小値に合わせる。`max_payload` を省略したときは大きくもする。Q-152 は A。Q-150 は既定値 1,376 で解決済みとした。交換の細部は、Opus 5.6 xhigh による調査の後に追加の質問で確かめる。修正後の `unicastRawGroupTest` は、規則のない物理ホストで 25 件が成功し、ファイアウォールの確認画面が出ないことも確かめた |
| 2026-12-22 19:49 | 大きさの交換の調査と検討用 Markdown の版 53 | Opus 5.6 xhigh が、種別ごとの返信の経路、載せる場所、分割と再送、メモリを調べた。決まらない 4 点を Q-153 から Q-156 で確認する。あわせて、監視の一覧の 1 台分の大きさの文書の誤り (16 バイトではなく 20 バイト) と、暗号化した場合の一覧の上限の計算の誤り (認証タグを数えていない) が見つかり、大きさの交換の実装で直す |
| 2026-12-22 20:00 | Q-153 から Q-156 の回答、送信の条件の変更と検討用 Markdown の版 54 | 4 件とも A (LADR-021)。あわせて、双方向の種別は大きさの交換が済むまで通信を始めないという対話の指示により、`unicast_raw_group` の固定の相手に接続の前でも送る仕様を改めた (LADR-022)。最終仕様に「送る大きさを両端で合わせる」の節と AC-30、AC-31 を加えた。ユーザーの指示 (最終仕様が全体のバランスから見て適切かをレビューして進める) に従い、独立したレビューの後に実装へ進む |
| 2026-12-22 20:07 | `unicast_raw_group` の送信の条件の変更の取り消しと検討用 Markdown の版 55 | ユーザーの指示により、`unicast_raw_group` は双方向として扱わず、RAW の送りっぱなしを保つ。Q-058 と Q-106 の動作に戻し、LADR-022 を改めた。相手の大きさは、分かった時点から合わせる。レビューの担当にも前提の変更を伝えた |
| 2026-12-22 20:09 | GROUP の定義の変更 | ユーザーの指示により、RAW の GROUP の 3 種は、片方向の RAW の送りっぱなしを保ったまま受信ポートを共用するもので、双方向として扱わないことにし、最終仕様の GROUP の定義と LADR-022 を改めた。正本の文書のうち `docs/functional-spec/transport.md` を直した。`docs/architecture.md` と公開ヘッダーのコメントは、TCP の停止の修正の後に、大きさの交換の実装とあわせて直す |
| 2026-12-22 20:14 | 最終仕様のレビューと検討用 Markdown の版 56 | Opus 5.6 xhigh が、設計に関わらない立場で最終仕様の全体を見直し、14 点を指摘した。判定は「直してから実装」。続きの印の全種別への適用、大きさが小さくなったときの再送、TCP と鍵の確立の大きさ、`health_timeout` が間隔以下の設定の拒否など 11 点を最終仕様に反映した。両端の MTU が大きく途中だけ小さい場合は、Q-151 で示した限界のとおり注意を記載する。これまでの回答を変える 3 点を Q-157 から Q-159 で、RAW の GROUP で大きさを決める材料 (対話の指摘) を Q-160 で確認する |
| 2026-12-22 20:26 | Q-157 から Q-160 の回答と検討用 Markdown の版 57 | 4 件とも A。Q-160 の補足により、全種別で `max_payload` を超えて広げないことにし、送る大きさの規則を「自局の上限で送り、相手のより小さい値を観測したら縮める」の 1 つにした (LADR-021)。`unicast_raw_group` の個別切断をなくし、最大の番号の記録は時間では忘れない (LADR-018)。証明書方式でも期限切れの後に送り続ける (LADR-022)。未回答の質問はなくなり、TCP の停止の修正の後に実装する |
| 2026-12-22 20:37 | GROUP の定義の見直しと検討用 Markdown の版 58 | ユーザーの確認を受けて、GROUP を「片方向の種別の性格を変えずに、送受信のポートを 1 つに共用する構成」と定義し直し、14 種別の目的と性格の表を最終仕様と機能仕様に加えた。`unicast_group` は、`unicast` と同じく相手を待たずに送ることに改めた (Q-081 の変更、LADR-023) |
| 2026-12-22 22:08 | cplat の MTU を返す関数の追加 | `cplat_net_local_ipv4_mtu()` と mock、テスト、文書を加えた (cplat 4f991642)。Linux で 32 件のテストが成功した。Windows での確認は、期限付きのロックの修正 (261222-cplat-windows-timed-lock) とまとめて行う |
| 2026-12-22 23:06 | 実装の計画と検討用 Markdown の版 59 | Opus 5.6 xhigh が、最終仕様の変更を 11 のコミットに分ける実装の計画を作った。暗号化なしでの番号の扱い、FIN の後の鍵の確立の時期、大きすぎるパケットの記録先など、これまでの回答か現行の動作から決まる点は、最終仕様の文言を直した。決まらない 3 点を Q-161 から Q-163 で確認する |
| 2026-12-23 03:21 | Q-162 と Q-163 の回答、Q-161 の見直しと検討用 Markdown の版 60 | Q-162 と Q-163 は A (LADR-021)。Q-161 は、出さない場合の問題を尋ねられて調べ直し、出さなくても問題がなく、出すと RAW の受信者がつながっているように見える欠点が分かったため、未回答のまま説明と推奨 (A から B) を直した |
| 2026-12-23 03:32 | Q-161 の回答と検討用 Markdown の版 61 | B (LADR-021)。補足で、RAW にも追い越しへの待ち合わせがあったほうが良いという指摘があった。既存の `reorder_timeout` は既定が 0 で、待った後に欠番が届かないと後続のデータも捨てることが分かり、既定の値を Q-164、待たせていたデータの扱いを Q-165 で確認する |
| 2026-12-23 03:41 | Q-164 と Q-165 の回答と検討用 Markdown の版 62 | どちらも A。Q-165 は、欠落した位置で切断と接続を通知する条件付き (LADR-024)。通知の順序が 1 つの待ち行列で守られることをコードで確かめた。最終仕様に「RAW の追い越しを待ち、届かない欠番は飛ばす」の節を加え、AC-10 を改めた。未回答の質問はなくなった |
| 2026-12-23 03:42 | cplat の MTU を返す関数の Windows での確認 | 検証機で `localIpv4Test` 25 件などが成功した。実機の値は、ループバックが上限なし (`UINT32_MAX`)、LAN と 0.0.0.0 が 1,500 バイトで、OS の表示と一致した |
| 2026-12-23 08:57 | 実装の 1 回目の受領と検討用 Markdown の版 63 | Opus 5.6 xhigh が、監視の設定の検査、続きの印、個別切断の削除、番号の記録、証明書方式の期限切れの 5 つを実装した。39 ディレクトリの 1,042 件が成功し、まとめ役が製品コードの差分をすべて読んで問題がないことを確かめた。残りのディレクトリのテストの後にコミットする。2 回目の設計で、最後のデータが失われたまま FIN が届いた場合の扱いが仕様から決まらないことが分かり、待つ長さを Q-166、通知の仕方を Q-167 で確認する。N 対 1 と GROUP の待ち合わせありの送信が、送れなくても成功を返す不具合は、AC-13 に反するため 2 回目で直す |
| 2026-12-23 09:04 | 2 回目の設計の確認と検討用 Markdown の版 64 | 受信状態を作り直す前に、待たせていたデータを渡し終える形に設計を直した (AC-10)。相手の再起動の通知が、GROUP と 1 対 1 の種別で異なることが分かり、Q-168 で確認する。回答までは、1 対 1 の動作を変えない |
| 2026-12-23 10:05 | 実装の 1 回目のコミット | 監視の設定の検査 (eded15f)、続きの印 (ddf6f98)、個別切断の削除と番号の記録と証明書方式の期限切れ (29ef519)。変更したソースを取り込む 40 のディレクトリがすべて成功した。共通のヘッダーだけが変わったディレクトリの一部は、ローカルでは動かさず、CI で確かめる。2 回目 (送信の結果、RAW の送信履歴、送信中の PING、追い越しへの待ち合わせ) の実装を始めた |
| 2026-12-23 12:10 | Q-166 から Q-168 の回答と検討用 Markdown の版 65 | 3 つとも A で、補足はない。最後のデータが欠けた場合の扱いを LADR-024 に加え、1 対 1 の種別での相手の再起動の通知を LADR-025 とした。最終仕様に「相手の再起動を、種別によらず切断と接続で知らせる」の節と AC-32 を加え、AC-10 を改めた。未回答の質問はなくなり、止めていた部分の実装を担当に依頼した |
| 2026-12-23 14:24 | 実装の 1 回目の CI の成功 | CI 51214802714 (ルート 581746ed) の全ジョブが成功した。ローカルで動かしていなかった、共通のヘッダーだけが変わったディレクトリと、Windows でのビルドとテストも、これで確かめた。警告の成果物はなく、注釈は公開サイトの大きさの既知の 1 件だけ |
| 2026-12-23 15:03 | 実装の 2 回目のコミット | 送信の結果を正確にする変更 (bdea73a)、RAW の送信履歴の領域 (0b6b387)、送信中の PING (9557495)、RAW の追い越しへの待ち合わせ (69eeb2e、LADR-024)、相手の再起動の通知 (14e0487、LADR-025)。変更したソースを取り込む 34 のディレクトリを含む 41 のディレクトリの 1,399 件が成功し、まとめ役が製品コードの差分をすべて読んで問題がないことを確かめた。新しい処理を 1 つずつ外した 33 通りすべてで、対応するテストが失敗することを担当が確かめた。棚卸しの残課題の BL-017 も解消した。`unicast_bidir` では、相手の再起動から再接続までの間に取り出した未送信のデータを、ほかの切断と同じく捨てるようになった。3 回目 (ヘッダーと既定の大きさ) の実装を始めた |
| 2026-12-23 15:13 | 3 回目の設計の確認と検討用 Markdown の版 66 | ヘッダーの `max_receive_payload`、受信側の確保、鍵の確立の大きさ、既定 1,376 の設計を確かめた。証明書方式の UDP に必要な最小の大きさは、OpenSSL 3.5.9 のソースから、208 ではなく 256 バイトと分かり、最終仕様を直した (動かして確かめるのは実装のとき)。`max_message_size` を超える 1 パケットのメッセージの扱いが仕様から決まらないため、Q-169 で確認する。ほかの部分の実装を始めた。3 回目と 4 回目の間は、大きさの設定が片側だけ 1,400 の構成で通信できない場合があるため、この間にリリースしない |
| 2026-12-23 18:21 | Q-169 の回答と検討用 Markdown の版 67 | A で、推奨する最小値の 1,376 を併記する補足があった (LADR-021)。最終仕様の「受信バッファーと計算」と AC-30 に加えた。未回答の質問はなくなった |
| 2026-12-23 19:14 | 実装の 2 回目の CI の成功 | CI 51262053463 (ルート 808e08a0) の全ジョブが成功し、2 回目の変更を Linux 8、9、10 と Windows で確かめた。警告の成果物はない |
| 2026-12-23 20:18 | 実装の 3 回目のコミット | ヘッダーの `max_receive_payload` (249a8bb)、1,376 バイトまでのパケットの受け取り (1d6325d)、鍵の確立のパケットの大きさと 256 バイト未満の拒否 (674c5dc)、既定値 1,376 (9093623)、`max_message_size` を超える 1 パケットのメッセージの破棄 (a7b0b56、Q-169)。変更したソースを取り込む 44 のディレクトリの 1,541 件が成功し、まとめ役が製品コードの差分をすべて読んで問題がないことを確かめた。証明書方式の UDP に必要な最小の大きさは、OpenSSL 3.5.9 で動かして確かめた (255 バイトでは最初の出力から失敗し、256 バイトでは確立した)。新しい処理を 1 つずつ外した 31 通りすべてで、対応するテストが失敗することを担当が確かめた。受け取れないデータグラムの Windows での動作は、モックで確かめただけのため、4 回目の後に検証機で確かめる。4 回目 (MTU の反映、相手に合わせた縮小、フロー制御の計算) の設計を始めた。4 回目が終わるまでリリースしない |
| 2026-12-23 20:20 | 4 回目の設計の確認と検討用 Markdown の版 68 | MTU からの上限、相手の値の観測、送る直前の分割、大きすぎる再送の REJECT、フロー制御の計算の設計を確かめた。縮めたときの余りの詰め方が仕様から決まらないため、Q-170 で確認する。設計の途中で、既存の不具合を見つけた。`unicast_bidir` で、受信者の役割の局が送った DATA が 1 個失われると、相手の再送の要求 (NACK) をすべて無視するため、その後のデータが届かなくなる。v20260917.0.0 以降のタグに含まれる。まとめ役がソースで原因を確かめた。`docs/config.md` の「双方が独立して NACK を行う」と AC-30 を満たすために必要な修正であり、4 回目の最初に単独のコミットで直す。Q-170 に依存しない部分の実装を始めた |
| 2026-12-23 20:22 | Q-170 の回答と検討用 Markdown の版 69 | ユーザーが対話で A を選んだ。補足はない。LADR-021 と最終仕様の「分割する場所と、大きさが変わったときの扱い」に反映し、担当に伝えた。未回答の質問はなくなった |
| 2026-12-23 22:23 | 実装の 4 回目の前半のコミット | `unicast_bidir` の受信者の役割の局が、再送の要求に応えるようにした (311dfe1)。UDP の自局の上限を、`max_payload` と「全経路の MTU の最小値 − 124」の小さいほうにした (e3727a1)。担当が、段階ごとに関係の深いディレクトリを動かし、失敗は 0 件だった。まとめ役が製品コードの差分をすべて読んで問題がないことを確かめた。修正前の動作に戻した確認では、対応するテストがすべて失敗した。関係するすべてのディレクトリの確認は、後半 (相手に合わせた縮小とフロー制御の計算) の後に行う。Windows での確認は、CI と検証機で行う |
| 2026-12-24 00:39 | 実装の 3 回目の CI の成功 | CI 51319254633 (ルート 3e79211a) の全 25 ジョブが成功し、3 回目の変更を Linux 8、9、10 と Windows で確かめた。警告の成果物はない。4 回目の前半の CI 51342923522 では、`windows-script` のジョブが、GitHub の実行環境との通信が途絶えて失敗した。このジョブが確かめるスクリプトは変えておらず、ほかの 4 回の実行では成功しているため、一過性の障害と判断し、残りのジョブの終了後に再実行する |
| 2026-12-24 03:46 | 実装の 4 回目の後半のコミット | 相手が受け取れる大きさに合わせた送出と、大きすぎる再送の REJECT (c9f3043)、フロー制御の計算 (98e24c9)。余りの詰め方は Q-170 の A のとおり。変更したソースを取り込む 35 のディレクトリの 1,531 件が成功し、まとめ役が製品コードの差分をすべて読んで問題がないことを確かめた。修正前の動作に戻す確認は 47 件で、最終の状態ではすべて対応するテストが失敗した。これで、最終仕様のうち送る大きさに関する実装がそろった。Windows、実際の NIC の MTU、性能は未確認で、検証機で確かめる |
| 2026-12-24 03:58 | 実装の 4 回目の前半の CI の成功 | CI 51342923522 (ルート 3b6197b8) で、`windows-script` の再実行が成功し、全 25 ジョブが成功した。警告の成果物はない。検証機での確認を始めた (cmk-lab1 と cmk-lab2 で MTU の違う 2 台の間の送受信、cmk-lab3 で Windows のビルドとテスト。その後に、変更の前後の性能の比較と、cmk-lab1 と cmk-lab3 の間の確認を行う) |
| 2026-12-24 04:42 | 検証機での確認の段階 1 の完了 | cmk-lab1 と cmk-lab2 (Linux) の間で、NIC の MTU を 1,400、1,500、9,000 の組み合わせにして確かめた。6 種別の両方向で、IP の断片は 0 件、65,535 バイトを含む全件が欠落も重複もなく届いた (MTU 1,400 と 1,500 の間は 7,560 件、9,000 と 1,500 の間も 7,560 件)。N 対 1 では、MTU の小さい相手が加わっても、ほかの相手への大きさは変わらなかった。使わない NIC の MTU が小さい場合の上限と診断出力も、仕様のとおりだった。`multicast` の途中加入では、先にいた受信者の、大きさが原因の切断は 0 回だった。まとめ役が、採取した記録を数え直して一致を確かめた。人工の損失を加えた場面で、送信ウィンドウから外れたことによる切断があり、変更の前の版と比べて、以前からの動作かを調べている。接続の前に失われた DATA には通知が出ないことを、`docs/config.md` に補った |
| 2026-12-24 05:49 | Windows の確認と、損失があるときの切断の調査 | cmk-lab3 で、4 回目までの版 (porter 349d8a9) のビルドと、8 ディレクトリの 835 件のテストが成功した (警告と異常終了は 0 件)。損失があるときの切断は、変更の前の 2 つの版でも同じ頻度で起き、今回の変更が原因ではないと分かった。残課題の BL-010 に、条件と回避策を記録した。変更の前後の性能の測定を、cmk-lab3 で始めた |
| 2026-12-24 06:09 | 変更の前後の性能の測定 | cmk-lab3 (Windows) で、porter a7b0b56 (3 回目まで) と 98e24c9 (4 回目まで) を、同じ cplat と `max_payload` 1,376 で交互に 6 組ずつ測った。処理件数の比 (後 ÷ 前、組ごとの比の中央値) は、`porter-bench` の条件 P1 の normal が 0.985、blocking が 0.995、P5 の normal が 1.003、blocking が 0.992、分割が起きる 65,535 バイト (P1 の normal) が 1.000 だった。どの条件も値の幅が重なり、はっきりした低下はない。P1 の normal では CPU 時間の比が 1.041 だが、変更の影響かばらつきかは、この測定では区別できない。まとめ役が、生の値から処理件数と CPU 時間を計算し直して一致を確かめた。cmk-lab1 と cmk-lab3 の間の確認を始めた |
| 2026-12-24 06:58 | Linux と Windows の検証機の間の確認 | cmk-lab1 と cmk-lab3 の間で、送る大きさと `unicast_raw_group` を確かめた。**GROUP** は、`max_payload` を省略した既定の設定で、2 経路の 3 場面を含む 16 場面がすべて合格した。IP の断片は 0 件で、12 月 22 日に欠落した 5,000 バイトのメッセージも全件届いた (AC-21 の 2 経路の場面)。個別切断は `POTR_ERR_UNSUPPORTED` を返して状態を変えない仕様に変わったため (AC-11)、判定の道具の基準を合わせてから判定した。**送る大きさ** は、MTU 1,400 の Linux と 1,500 の Windows、9,000 と 1,500 の組み合わせで合格した。**不具合が 1 件** 見つかった。Windows で、NIC の IPv4 の MTU を `Set-NetIPInterface` で小さくしても、自局の上限が下がらず、IP の断片になる (データは全件届いた)。`cplat_net_local_ipv4_mtu()` が、OS が IPv4 の分割に使う値ではなく、アダプター自身の MTU を返しているためである。まとめ役がソースで原因を確かめ、cplat の修正を始めた (cplat の先行の修正は、2026-12-23 にユーザーが承認済み)。WSL と物理ホストの間の確認は、ユーザーがファイアウォールの規則を加えたため、続けて行う |
| 2026-12-24 07:22 | WSL と物理ホストの間の `unicast_raw_group` の確認 | porter 349d8a9 で、1 経路の 13 場面 (認証の 3 方式、固定の相手と範囲の端局、先に開く側の入れ替え、証明書の名前の不一致) がすべて合格した。`max_payload` を省略した既定の設定で、5,000 バイトのメッセージも全件届いた。cmk-lab1 と cmk-lab3 の間の 2 経路の 3 場面の合格と合わせて、AC-21 の 2 台間の手動確認を満たした |
| 2026-12-24 07:57 | Windows の MTU の取得元の修正 | `cplat_net_local_ipv4_mtu()` が、Windows で IPv4 のインターフェイスに設定された MTU を返すようにした (cplat 5db0c78e。testfw 81203a4 に `GetIpInterfaceEntry` のモックを追加)。cmk-lab3 で、不合格だった場面をやり直し、すべて合格した。IPv4 の MTU を 1,400 にした場面の断片は 48,404 個から 0 個になり、使わない NIC の MTU を 1,200 にした場面では上限が 1,076 に下がった。単体テストは cmk-lab3 で 33 件、WSL で 28 件が成功し、修正前のソースでは加えた 8 件だけが失敗した。実際の VPN の NIC では確かめていない。最終仕様の関数の説明にも、返す値の意味を加えた |
| 2026-12-24 08:06 | 受入条件と正本文書の照合と検討用 Markdown の版 70 | 実装とは別の担当が、受入条件の 32 件と、正本文書への反映、残課題を照合した。満たすものが 7 件、一部だけのものが 18 件、後続のフェーズのため対象外のものが 7 件で、根拠がまったくないものはない。一部だけのもののほとんどは、テストで入力していない組み合わせが残るもの。仕様と実装の食い違いは、開けない経路を通信記録ではなく診断出力に残している点の 1 件だった。正しい対応が一意に決まらないため、Q-171 で確認する。文書の古い記載 (プロトコルの版 5 など) と、テストの不足は、この案件で直す |
| 2026-12-24 08:24 | 正本文書と公開ヘッダーの説明の修正 | 照合で見つかった誤りと不足を、文書 19 件とヘッダー 3 件で直し、旧設定からの移行方法を `docs/config.md` に加えた (caa6390)。機能仕様の要件のうち、廃止した個別切断の操作 (`POTR-DELIVERY-FUNC-040`) と、最終仕様に反する要件 (`POTR-DELIVERY-FUNC-042`) を削除した。局の数の上限について、「範囲を分けて別のメンバー ID にする」という案内は、局の数を名簿全体で合計するため誤りで、最終仕様も直した。診断出力の `peer_id` の表示が 32 ビットに切り詰められる点と、送信スレッドのコメントの古い数値は、テストの追加の後に直す |
| 2026-12-24 08:34 | 実装の 4 回目の後半の CI の成功 | CI 51410709153 (ルート 2e116df0) の全 25 ジョブが成功し、相手に合わせた大きさとフロー制御の計算を、Linux 8、9、10 と Windows の porter のすべてのテストで確かめた。警告の成果物は 1 件で、Linux 9 (GCC 11) が `potr_send_thread.c` の `udp_send_path_dest()` の配列 `datagrams` に出した `-Wmaybe-uninitialized` である。呼び出し側は必ず 1 個以上のパケットを渡すため実害はないが、テストの追加の後に直す。cplat の Windows の MTU の修正は、CI 51458472231 で確かめている |
| 2026-12-24 10:09 | Q-171 の回答と検討用 Markdown の版 71 | ユーザーが対話で A を選んだ。補足は「通信できていないので通信記録には残せないと思っている」。開けない経路は診断出力に残すものとし (LADR-026)、最終仕様、AC-04、`docs/config.md` を実装に合わせた。製品のコードは変えていない。未回答の質問はなくなった |
| 2026-12-24 10:51 | 受入条件のテストの追加 | 照合で足りないとされた条件のテストを、13 のディレクトリに加えた (ac33db11)。13 のディレクトリの 1,025 件が成功し、対応する製品の処理を外すとテストが失敗することを、担当が確かめた (並行送信の排他など 3 つの処理を除く)。鍵の世代と一巡の境界、認証の失敗の計数も、サービスの単位で確かめた。製品の不具合が 1 件見つかった。認証の失敗でサービスの受信を止めた後の `potr_service_send()` が、仕様の `POTR_ERR_DISCONNECTED` ではなく `POTR_ERR_OUT_OF_MEMORY` を返す。`potr_internal_handle_acquire()` が、継続できない原因によらず同じコードを返しているためである。この不具合と、CI の警告、`peer_id` の表示の切り詰め、古いコメントの 4 点を直し、影響するディレクトリの確認を始めた |
| 2026-12-24 12:50 | テストの追加で見つかった不具合などの修正 | 継続できないサービスへの操作が、止まった原因のコードを返すようにした (3157c4b)。診断出力の `peer_id` を 64 ビットで表示し、GCC 11 の警告と古いコメントを直した (490b394)。変更したソースを取り込む 25 のディレクトリのテストがすべて成功した。Windows の MTU の修正の CI 51458472231 は、全 25 ジョブが成功した。警告の成果物は 1 件で、内容は今回直した GCC 11 の警告と同じだった |
| 2026-12-24 12:57 | 受入条件の再判定と決定の記録の照合 | 照合した担当が、一部だけ満たすとした 18 件を見直し、15 件が満たすに変わった。残る 3 件のうち、AC-04 と AC-08 は、テストの確認が 1 点ずつ足りないため追加する。AC-21 は、止まった原因のコードを返す修正に説明が追い付いていない点が残っていたため、公開ヘッダーと `docs/api.md` を直した。簡易 ADR では、後の決定で変わったのに古いまま残っていた 11 か所と、鍵の導出の入力の抜けを直した。残課題は、BL-005 を対応済みとし、BL-006、BL-007、BL-009 の本文をいまの実装に合わせた |
| 2026-12-24 13:40 | AC-04 と AC-08 の残りのテスト | 開けない経路の警告が診断出力に残ることと、起動前と停止後の固定の相手へ実際に送出することを確かめるテストを加えた (0869b69)。2 つのディレクトリの 142 件が成功し、製品の処理を外した 7 通りすべてで、対応するテストが失敗することを担当が確かめた。受入条件のうち、残りは AC-21 の全体のテストだけで、この版の CI の結果で判定する |
| 2026-12-24 16:55 | CI で見つかったテストの誤りの修正 | CI 51503917405 (ルート ba87b68c) で 2 つのジョブが失敗した。`windows-porter-others` は、`unicastRawGroupDeliveryTest.cc` のラムダ式の中で、外側の関数の定数を配列の大きさに使った宣言が、MSVC の C2131 になった。`linux-ol10 / porter-others` は、`payloadLimitTest` の `multicast_raw_9000_8876_to_9000_1376` で、受信側が捨てる組み合わせのときに、パケットの到着を待たずに大きさを確かめていた。どちらもテストの誤りで、製品は変えていない。定数を静的にし、到着を待ってから確かめるように直した (870d135)。cmk-lab3 の MSVC で、小さいソースによる再現と、直した書き方で通ることを確かめた。Linux の 2 ディレクトリの 203 件が成功し、片方向の RAW の組み合わせは 20 回の繰り返しでも失敗がなかった。CI 51511149301 (ルート 5c808b71) にも同じ誤りがあるため、受入条件の判定は、修正を含む次の CI で行う。古い版の CI 51503917405 は、残りの 3 つのジョブを待たずに止めた |
| 2026-12-24 21:56 | 案件末の全体テストの成功と受入条件の判定 | CI 51540417450 (ルート c19a284e、porter 4656515) の全ジョブが成功した。警告の成果物は 0 件、注釈は既知の 1 件 (Pages の成果物の大きさ) だけ。porter のテストは、Windows の 74 ディレクトリの 2,111 件と、Oracle Linux 8、9、10 の各 74 ディレクトリの 2,253 件がすべて成功し、失敗は 0 件。これで AC-21 を満たし、範囲外の 7 件を除く 25 件の受入条件をすべて満たした。簡易 ADR は、12 時 57 分の照合で最終の内容にしてある |
| 2026-12-24 21:56 | 残課題の整理 | 解消した BL-005 を除き、フェーズ 4 から 7 の課題を、BL-011 から BL-015 として転記した。対策元の `261218-porter-service-reorganization-backlog.md` に、各課題の結果と転記先を記録した。BL-001 と BL-002 は、`261220-porter-session-state-reset` の通しの試験の Windows の結果 (CI 51551058416) で解消を判定し、その後に整理済みとする |
| 2026-12-24 23:04 | 残課題の整理の完了 | `261220-porter-session-state-reset` の試験が Windows でも成功したため、解消した BL-001 と BL-002 を残課題一覧から除き、整理済みとした。残る課題は 12 件 (BL-003、BL-004、BL-006 から BL-015)。課題 ID は振り直していない。成果物の承認は、ユーザーの方針により、全案件の完了時にまとめて求める |
| 2026-12-26 15:31 | 成果物の承認 (第 3 ゲート) | ユーザーが対話で「成果を承認します。」と回答し、24 件をまとめて承認した。案件を完了とした |

## 反映と検証の記録

未着手。作業後の対応箇所、検証結果、未完了項目を記録します。

### フェーズ 3 の 2 台間の確認 (cmk-lab1 と cmk-lab3、2026-12-22)

- **環境と版**: Oracle Linux 9.9 と Windows 11 24H2 の Hyper-V の仮想マシン。2 つのサブネットで 2 経路を使えます。porter 1b1e06f、プロトコルの版 6。公開 API だけを使う確認用のプログラムを、それぞれの検証機で、出荷するライブラリにリンクしました。
- **結果**: 16 場面を 2 回ずつ実行し、2 回とも同じ結果でした。

Table: 2 台間の確認の結果

| 場面 | 結果 |
| --- | --- |
| 固定の 2 局 (暗号化なし、事前共有鍵、証明書 × 先に起動する局 2 とおり) の 6 場面 | 不合格。5,000 バイトの連続送信だけが不合格で、ほかの項目は合格 |
| 固定の局と範囲の端局 (同じ 3 方式 × 固定の局の OS 2 とおり) の 6 場面 | 合格 |
| 証明書の名前の不一致 | 合格 (接続を拒否) |
| 2 経路 (3 方式) の 3 場面 | 合格 |

- **5,000 バイト以外の送信**: 全場面で、欠落、重複、順序の入れ替わりは 0 でした。
- **2 経路**: 片方ずつ遮断しても、欠落と重複は 0 で、端局の切断の通知は出ませんでした。経路の切断と復旧は、正しい番号で通知されました。
- **個別切断**: 監視の期限 (5 秒) の間は戻らず、5.02 秒から 5.99 秒後に 1 回だけ戻りました。3 つの認証の方式で同じでした。固定の相手の `peer_id` は変わらず、範囲の端局は新しい値になりました。
- **5,000 バイトの送信**: 各方向 50 件のうち 27 件から 48 件が届きませんでした。既定の `max_payload` 1,400 では IP の断片に分かれ、短いパケットに追い越されるためです。1,376 にした追加の 2 回では、6 場面のすべての項目が合格しました。
- **判定の修正**: 2 台の時計の補正の残り (約 0.05 秒) のため、相手の動作による通知が、判定の時間の枠より早く見える項目がありました。結果を見た後で、枠に 0.2 秒の許容を加えて判定し直しました。変わったのは切断と接続の通知の時刻の項目だけで、データの欠落の判定は変わりません。元の判定の記録も保存しています。
- **後片付け**: 受信の許可、経路の遮断の規則、送ったファイルを消したことを確かめました。
- **残り**: WSL と Windows の物理ホストの間の確認と、修正の後のやり直し。

### フェーズ 3 の 2 台間の確認 (WSL と Windows の物理ホスト、2026-12-22)

- **環境と版**: WSL2 の Oracle Linux 8.10 と Windows のホスト。サブネットは 1 つで、1 経路の 13 場面を実行しました。物理ホストは porter 7292c82、WSL は 1b1e06f (`prod` のソースは同じ)、プロトコルの版 6。
- **既定の設定 (19:16 から 19:28)**: 固定の局と範囲の端局の 6 場面と、証明書の名前の不一致の 1 場面が合格しました。固定の 2 局の 6 場面は、29 項目のうち 26 項目が合格し、5,000 バイトの連続送信と、それに伴う接続の繰り返しだけが不合格でした。50 件のうち届かなかったのは、WSL から Windows が 45 件から 47 件、Windows から WSL が 3 件から 12 件です。末尾の断片だけの通知は 320 件ありました。
- **`max_payload` 1,376 (19:30 から 19:36)**: 固定の 2 局の 6 場面のすべての項目が合格しました。欠落、重複、順序の入れ替わり、末尾の断片だけの通知は 0 件です。
- **個別切断**: 5.03 秒から 6.00 秒後に 1 回だけ戻りました。`peer_id` の推移は検証機と同じです。
- **判定**: 不合格の原因は検証機での確認と同じです。Q-149 の対応と、Q-151 と Q-152 で決める MTU の対応を実装した後に、既定の設定でやり直して AC-21 を判定します。
