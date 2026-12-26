<!--
生成元: agree-before-implement スキル
文書種別: 全体管理文書 (overview)
最終更新日時: 2026-12-26 12:22:28 JST
最終更新エージェント: claude code (session_01KJc53T1R1GDcwNHSVt5a4a)
稼働 OS: Linux (WSL)
下流文書: `261212-porter-packet-trace-discussion.md` (検討用 Markdown)、`261212-porter-packet-trace-lightadr.md` (簡易 ADR)、`261212-porter-packet-trace-design.md` (最終仕様)、`261212-porter-packet-trace-backlog.md` (残課題一覧)。未作成の場合や、削除されている場合があります。
再開手順: このファイルを開いたエージェントは、作業の前に agree-before-implement スキルを読み込んでください。同一セッション内で会話の文脈が要約 (コンパクション) された後や、長い中断の後に作業を続ける場合も再開として扱います。この文書と、ユーザーが編集した最新の検討用 Markdown を読み直し、作業 WBS と実態 (対象成果物の内容や差分、生成物、検証結果など) を照合したうえで、`← **CURRENT**` の項目 (並行作業中の待ち状態で `← **CURRENT**` がない場合は実施中 (🔁️) の項目) から再開します。最終更新エージェントのセッション情報や稼働 OS・最終更新日時が参照可能であれば再開時のコンテキストや環境差分の把握に利用し、別エージェントや別環境・別 OS からの引き継ぎ、担当変更によりセッションが見つからない場合も異常とせず、文書の記載から継続してください。`← **CURRENT**` の項目は処理が中止された項目である場合があり、どこまで進んでいたかは文書だけでは分かりません。対象成果物の内容を確認して実施済みの範囲を特定してから、作業を再開してください。`← **CURRENT**` がなく、作業 WBS がすべて完了 (✅) であれば、この案件の合意フローは完了しています。
-->

# 261212 porter 送受信トレース 全体管理

## 案件の識別

検討 ID: 261212-porter-packet-trace

検討用 Markdown の版: 49

状態: 作業完了、成果物の承認待ち (前提合意版 26 の最終仕様を承認済み。4.2c は完了。前提合意版 28 の改訂部分を承認済み。前提合意版 30 の改訂部分を承認済み。作業 WBS の 4.2a の公開 API と CLI は完了し、定期確認は 4.3 と合わせて行う)。前提合意版 32、36、38、45、47、49 の改訂部分を承認済み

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
    - ✅ 1.18. 改訂した最終仕様のレビュー (Fable) の指摘から、版 14 の質問 ([Q-094](261212-porter-packet-trace-discussion.md#q-094-トレースだけで要求中の相手が送出上限にも達している場合の積算) から [Q-109](261212-porter-packet-trace-discussion.md#q-109-windows-の-ci-での-lua-の解析器の検証)) の作成
    - ✅ 1.19. 版 14 の回答の受付と検証 ([Q-094](261212-porter-packet-trace-discussion.md#q-094-トレースだけで要求中の相手が送出上限にも達している場合の積算) から [Q-109](261212-porter-packet-trace-discussion.md#q-109-windows-の-ci-での-lua-の解析器の検証)。2026-12-13 08:28:39 JST 保存の回答で、すべて解決済み)
    - ✅ 1.20. 最終仕様の改訂で回答から一意に決まらなかった点から、版 15 の質問 ([Q-110](261212-porter-packet-trace-discussion.md#q-110-cli-の置き換えの再試行の間隔) から [Q-112](261212-porter-packet-trace-discussion.md#q-112-サービス設定のない専用ファイルを-cli-が新規作成する場合)) の作成
    - ✅ 1.21. 版 15 の回答の受付と検証 ([Q-110](261212-porter-packet-trace-discussion.md#q-110-cli-の置き換えの再試行の間隔) から [Q-112](261212-porter-packet-trace-discussion.md#q-112-サービス設定のない専用ファイルを-cli-が新規作成する場合)。2026-12-13 08:43:20 JST 保存。Q-111 と Q-112 は解決、Q-110 は Q-104 との食い違いを Q-113 で確認)
    - ✅ 1.22. 版 16 の回答の受付と検証 ([Q-113](261212-porter-packet-trace-discussion.md#q-113-cli-の再試行の合計時間) から [Q-115](261212-porter-packet-trace-discussion.md#q-115-記録設定を取り消す対象の範囲)。CLI の取り消しの操作は対話での追加の指示による。2026-12-13 08:54:39 JST 保存の回答ですべて解決済み。Q-110 も Q-113 で解決)
    - ✅ 1.23. 作業 WBS の 4.2 の実装で見つかった未定の点 (専用ファイルの構造と項目名、有効・無効と詳細度の関係、保存先の省略、MB の単位) の、版 23 の質問 ([Q-125](261212-porter-packet-trace-discussion.md#q-125-専用ファイルの構造と項目名) から [Q-128](261212-porter-packet-trace-discussion.md#q-128-容量の-mb-の単位)) の作成と回答の受付 (A、A、B、A。Q-125 の補足で専用ファイルを JSONC とする。LADR-016)
    - ✅ 1.24. 版 23 の回答の検証で見つかった、実行中の読み直しで値の誤りがある場合の扱い ([Q-129](261212-porter-packet-trace-discussion.md#q-129-実行中の読み直しで値の誤りがある場合)) と、ほかのサービスの記録設定の誤りの影響 ([Q-130](261212-porter-packet-trace-discussion.md#q-130-ほかのサービスの記録設定の誤りの影響)) の質問の作成と回答の受付 (A、A。LADR-016)
    - ✅ 1.25. 最終仕様に項目の表を書くために見直して見つかった、省略時の値、値の範囲、保存先の相対パス、本文を許可する種別の書き方の質問 ([Q-131](261212-porter-packet-trace-discussion.md#q-131-記録設定の項目を省略した場合の値)、[Q-132](261212-porter-packet-trace-discussion.md#q-132-容量と世代数の値の範囲)、[Q-133](261212-porter-packet-trace-discussion.md#q-133-保存先の相対パスの起点)、[Q-134](261212-porter-packet-trace-discussion.md#q-134-本文を許可する制御種別の書き方)) の作成と回答の受付 (C (`enabled` の省略時は `true`)、A、A、A。LADR-016)
    - ✅ 1.26. 作業 WBS の 4.2a の着手前に見つかった、CLI のコマンド名、操作と対象の指定の書き方、値の書き方、置き換える前の検査の、版 27 の質問 ([Q-135](261212-porter-packet-trace-discussion.md#q-135-専用ファイルを変更する-cli-のコマンド名)、[Q-136](261212-porter-packet-trace-discussion.md#q-136-cli-の操作と対象の指定の書き方)、[Q-137](261212-porter-packet-trace-discussion.md#q-137-cli-で値を変更する場合の値の書き方)、[Q-138](261212-porter-packet-trace-discussion.md#q-138-cli-が置き換える前の検査)) の作成と回答の受付 (4 件とも A。2026-12-15 05:12:21 JST 保存)
    - ✅ 1.27. 4.2a の CLI の着手で見つかった、CLI が専用ファイルのパスの導出と検査に使う手段の、版 29 の質問 ([Q-139](261212-porter-packet-trace-discussion.md#q-139-cli-が専用ファイルのパスの導出と検査に使う手段)) の作成と回答の受付 (A。2026-12-15 05:24:37 JST 保存)
    - ✅ 1.28. 4.3 の実装で見つかった、出力先の分け方、保存先がない場合、引き下げ時の上限、削除の失敗の、版 31 の質問 ([Q-140](261212-porter-packet-trace-discussion.md#q-140-サービスを開くたびに出力先を分ける方法)、[Q-141](261212-porter-packet-trace-discussion.md#q-141-保存先のディレクトリがない場合)、[Q-142](261212-porter-packet-trace-discussion.md#q-142-容量上限を引き下げた場合に満たす上限)、[Q-143](261212-porter-packet-trace-discussion.md#q-143-世代の削除に失敗した場合)) の作成と回答の受付 (すべて A。2026-12-16 07:59:59 JST 保存)
    - ✅ 1.29. 4.4 と 4.5 の実装で見つかった、通信記録の準備で資源を確保できない場合の開く処理の、版 33 の質問 ([Q-144](261212-porter-packet-trace-discussion.md#q-144-通信記録の準備で資源を確保できない場合の開く処理)) の作成と回答の受付 (A。2026-12-16 10:45:30 JST 保存)
- ✅ 2. 前提合意と残懸念の解消 (第 1 ゲート: 最終仕様作成への着手。版 14 での通過を版 15 の質問の追加で取り消し、版 16 で再び通過。版 22、版 26、版 28、版 30 でも再び通過)
    - ✅ 2.1. 全論点に対する未解決事項および質問の解消確認
    - ✅ 2.2. 方針・前提条件の合意確定 (簡易 ADR の決定事項と、根拠となった解決済み Q の回答またはユーザーの明示的な指示との一致を確認し、懸念がないことをもってフェーズ 2 へ着手)
- ✅ 3. 最終決定事項 (最終仕様) の作成と承認の受付
    - ✅ 3.1. `261212-porter-packet-trace-design.md` の作成 (版 14 の回答と、下記の「最終仕様の改訂で反映する修正」を反映して改める。版 9 で作成済み。版 10 から版 13 の回答を反映して改める。`docs/protocol.md` とプロトコルの実装、cplat の所有者だけが読み書きできるファイルの API と mock を成果物の表に加える、Wireshark の Lua の解析器と `tshark` のテスト、CI のコンテナーへの `tshark` の追加も加える)。版 14 の回答と修正 13 件は反映済み (Fable、2026-12-13 08:36)。版 15 と版 16 の回答 (CLI の対象の指定、クリアと無効化、再試行) も反映済み
    - ✅ 3.2. 最終仕様における受入条件と整合性の確認 (Fable による改訂版のレビューを含む)。Fable のレビューで A 5 件、B 11 件、C 11 件の指摘を受け、判断が要る点を版 14 の質問にし、質問なしで反映できる修正を下記の「最終仕様の改訂で反映する修正」に記録
    - ✅ 3.3. 第 2 ゲート (前提合意版 16 の最終仕様を 2026-12-13 09:14:22 JST に承認)
    - ✅ 3.4. 第 2 ゲートの再承認 (前提合意版 22。プロセスの終了時の扱い (Q-116 から Q-118)、close の打ち切りの方式 (Q-119 から Q-124、最長 2 秒、64 KiB ごとにフラグを確かめる)、複数のサービスを閉じる場合の記載を加えたため。2026-12-13 10:45:19 JST に承認)
    - ✅ 3.5. 第 2 ゲートの再承認 (前提合意版 26。「専用ファイルの形式と項目」の節 (JSONC、サービス ID のキー、9 個の項目の型、省略時の値、範囲) を加え、値の誤りと自分のサービスだけの検査を状態の表に加え、詳細度の「無効」を `enabled` の `false` とし、容量の表記を MiB に改め、検証方法に形式と項目の確認を加えたため。2026-12-14 07:43:09 JST に承認)
    - ✅ 3.6. 第 2 ゲートの再承認 (前提合意版 28。「専用ファイルを変更する CLI」の節に、コマンド名 `porter-trace-config`、コマンド ライン、値の書き方の表、`set` の置き換える前の検査を加えたため。2026-12-15 05:17:36 JST に承認)
    - ✅ 3.7. 第 2 ゲートの再承認 (前提合意版 30。「専用ファイルを変更する CLI」の節に porter の公開 API (専用ファイルのパスの導出と解放、専用ファイルだけの検査) を加え、成果物の表に公開 API と CLI の行を加えたため。2026-12-15 05:34:42 JST に承認)
- ✅ 4. 承認された最終仕様に従った作業の実施
    - ✅ 4.0. 着手前の確認: (1) 再送の DATA の本文を平文で記録できるか (送信ウィンドウが保持する本文の形)。できない場合は、平文の指定のときの再送の扱いを最終仕様に加えて承認を受け直す。(2) Linux で、切り離したトレースのスレッドが動いたままプロセスが終了する場合の動作 (結果: (1) は記録でき仕様の変更は不要。(2) は [Q-116](261212-porter-packet-trace-discussion.md#q-116-プロセスの終了時に残ったトレースのスレッドの扱い) から [Q-118](261212-porter-packet-trace-discussion.md#q-118-プロセスの終了時の未出力の記録の喪失) の回答 (2026-12-13 09:25:36 JST 保存) で決まり、最終仕様を前提合意版 17 に改めた)
    - ✅ 4.1. 独立した通信記録の機能仕様、docs/functional-spec/README.md、docs/functional-spec-guideline.md の主語表を更新 (kiro-cli (auto) が `docs/functional-spec/trace.md` (要件 90 件) を作成し、README と主語表を同期。機能仕様の検査は指摘なし)
    - ✅ 4.2. 構成ファイルの仕様 (`docs/config.md`、`prod/sample-config/porter-services.jsonc`) と構成の解析 (`prod/libsrc/porter/protocol/config_*.c`) の更新 (kiro-cli (opus) が作成した仮の実装を、前提合意版 26 に合わせて直す)
    - ✅ 4.2d. cplat の絶対パスの判定 (`cplat_path_is_absolute()`。`crt/path.h`、実装、mock_cplat、テスト、exportTest、api-cheatsheet、機能仕様。kiro-cli (opus) に依頼)
    - ✅ 4.2a. トレース専用ファイルの定期確認と対象サービスの設定を変更する CLI の実装 (prod/src/cmd/ 配下) (CLI は 4.2c の所有者と権限の引き継ぎを使うため 4.2c の後に行う。定期確認はトレースのスレッドの上で動くため 4.3 と合わせて行う) (CLI `porter-trace-config` は、[Q-139](261212-porter-packet-trace-discussion.md#q-139-cli-が専用ファイルのパスの導出と検査に使う手段) で決めた porter の公開 API (専用ファイルのパスの導出と検査) を加えてから作る) (公開 API `potr_trace_config_path_derive()`、`potr_trace_config_path_free()`、`potr_trace_config_validate_file()` と CLI `porter-trace-config` は完了。porter 4b94bea、97b6b44、de49ebf。Linux、Windows 側のセッション、CI 49409019718 で確認済み。残りの定期確認は 4.3 と合わせて行う) (定期確認は 4.3 とともに実装し、Linux の単体テストが成功。 Windows は CI 49798069966 (root 65ae7aae) で成功)
    - ✅ 4.2b. プロトコルの版 6 (`docs/protocol.md`、`prod/include/porter/porter_const.h`、フロー制御の実装、`docs/interop-test.md`。理由の 1 バイト、破棄する組み合わせ、受信側と送信側の規則、RAW モードの扱い) (両 OS で成功)
    - ✅ 4.2c. cplat の 3 つの部品 (`CPLAT_FILE_OPEN_OWNER_ONLY`、所有者と権限の引き継ぎ、スレッドによるライブラリへの参照の保持) と、mock_cplat、testfw の mock、exportTest、api-cheatsheet、機能仕様の同期。P04 の cplat の段階 (段階 4 から 6) の後に行う (段階 4 から 6 は完了。API は `CPLAT_FILE_OPEN_OWNER_ONLY`、`cplat_file_copy_security()`、`cplat_thread_create_holding_module()` とし、kiro-cli (opus) に依頼) (app/cplat f0e47e79、framework/testfw の mock を含む。Linux の fileTest、syncTest、exportTest が成功。Windows の確認は成功 (app/cplat 7d049f59)。CI 49277157358 は成功。Doxygen の参照名を直した (app/cplat 5562193c)。修正を含む CI 49335773536 も成功し、注釈と警告はない)
    - ✅ 4.3. 記録の保持とファイル出力の実装 (4.2a の残りの定期確認を含む。実装と Linux の単体テストは完了 (porter 94171d5)。版 31 の質問はすべて推奨の A で、実装の変更は不要。版 32 の改訂部分は承認済み。CI 49710175544 で失敗したテストの 3 件を直し、 Windows は CI 49798069966 (root 65ae7aae) で成功)
    - ✅ 4.4. 送受信の記録点の組み込み (4.5 とともに Fable に委譲) (`prod/libsrc/porter/infra/potr_socket_io.c`、`prod/libsrc/porter/protocol/packet_seal.c`、受信スレッドなど)。再送の印は封緘の関数の中では付けられないため、呼び出し元 (`thread/thread_recv_window.c` の NACK による再送、`thread/potr_send_thread.c` の TCP の送り直し) から渡す。`slot_send_packet()` は NACK と REJECT の送出にも使うため、DATA の再送だけに印を付ける。Windows は CI 49798069966 (root 65ae7aae) で成功
    - ✅ 4.5. potr_service_open() の 6 引数化、prod/ と test/ の呼び出し元の移行と再ビルド、prod/include/、test/src/libporter/exportTest/exportTest.cc、docs/api.md の同期 ([Q-039](261212-porter-packet-trace-discussion.md#q-039-引数の省略と既存コードの互換性)) (4.4 とともに Fable に委譲)。Windows は CI 49798069966 (root 65ae7aae) で成功
    - ✅ 4.6. pcapng の形式仕様、解析手段、再送と記録欠落の集計ツールの作成 ([Q-019](261212-porter-packet-trace-discussion.md#q-019-分析用の付属物) で決定) (両 OS で成功)
    - ✅ 4.6a. CI のコンテナーの定義 (`/home/user/oracle-linux-container`) への `tshark` の追加 (取りやめ。[Q-145](261212-porter-packet-trace-discussion.md#q-145-tshark-を使うテストを動かす-ci-の-os) の回答により、CI に `tshark` を導入しない)
    - ✅ 4.7. 単体テストの追加 (`test/` 配下、付属のスクリプトは `bin_test/`)
    - ✅ 4.8. 正本ドキュメントおよびコード コメントへの永続的知見の反映 (`docs/architecture.md` など)
    - ✅ 4.9. 局所テスト (`make`、`make test`、`.warn` の確認) と、機能仕様の検査 (`python3 app/general/bin/check_functional_spec.py`)、`text_style_jp.py` の実施
    - ✅ 4.10. 性能の測定 (porter-bench への専用ファイルのパスの引数の追加、`porter_bench_ab.py` の版ごとの引数と件数・回数の指定、`bin_test/test_porter_bench.py`、`docs/performance-measurement.md` を含む) (`porter-bench`、`bin/porter_bench_ab.py`) と受入条件 ([Q-021](261212-porter-packet-trace-discussion.md#q-021-性能の受入条件)) への適合確認
    - ✅ 4.11. 簡易 ADR (`261212-porter-packet-trace-lightadr.md`) の最終確認
    - ✅ 4.12. 残課題一覧 (`261212-porter-packet-trace-backlog.md`) の再構築と整理
- ⏸️ 5. 成果物の承認の受付 (第 3 ゲート)
    - ⏸️ 5.1. 成果物・検証結果・残課題の提示
    - ⏸️ 5.2. 対話セッションにおける成果物の承認の受付 (「承認」または「完了」の受領によるスキル完了)

## 対象と参照資料

対象成果物: porter (`app/porter`、リポジトリ `Hondarer/app_porter`) の送受信トレース機能。具体的なファイルは最終仕様で確定します。

第 1 ゲートを通過しました。最終仕様の承認までは、検討記録と最終仕様だけを更新します。

書き込み可能な検討文書: この文書、検討用 Markdown (`261212-porter-packet-trace-discussion.md`)、簡易 ADR (`261212-porter-packet-trace-lightadr.md`)、残課題一覧 (`261212-porter-packet-trace-backlog.md`)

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
| 範囲・境界 | 確認済み | 対話での追加の指示 (CLI のクリアと無効化) は、両方の操作とすべてのサービスの指定を設けることで決まりました (LADR-005)。抑制の範囲は [Q-055](261212-porter-packet-trace-discussion.md#q-055-抑制する通信の範囲)、既定のメモリ容量と本文の長さは [Q-048](261212-porter-packet-trace-discussion.md#q-048-未出力の記録に使う既定容量)、[Q-049](261212-porter-packet-trace-discussion.md#q-049-先頭だけを記録する長さ)、容量の指定は [Q-043](261212-porter-packet-trace-discussion.md#q-043-ファイル容量の指定) 〜 [Q-045](261212-porter-packet-trace-discussion.md#q-045-未出力の記録のメモリ上限)、変更対象は [Q-038](261212-porter-packet-trace-discussion.md#q-038-実行中に変更できる項目)、制御種別は [Q-029](261212-porter-packet-trace-discussion.md#q-029-本文の保存を許可できる制御種別)、本文の扱いは [Q-004](261212-porter-packet-trace-discussion.md#q-004-初期状態) 〜 [Q-007](261212-porter-packet-trace-discussion.md#q-007-記録する位置)、共通化と機能分類は [Q-022](261212-porter-packet-trace-discussion.md#q-022-部品の配置先) 〜 [Q-023](261212-porter-packet-trace-discussion.md#q-023-機能仕様での扱い) |
| 入力・根拠 | 確認済み | 初回の要求と今回の目標は LADR-001、LADR-002 に記録。参照版は上記のとおり |
| 整合性・依存関係 | 確認済み | 版 14 の質問 ([Q-094](261212-porter-packet-trace-discussion.md#q-094-トレースだけで要求中の相手が送出上限にも達している場合の積算) から [Q-109](261212-porter-packet-trace-discussion.md#q-109-windows-の-ci-での-lua-の解析器の検証)) は解決しました。版 10 と版 11 の回答で、抑制の理由をプロトコルで区別する形式と送信側の扱いが決まりました ([Q-081](261212-porter-packet-trace-discussion.md#q-081-抑制の理由を区別するパケットの形式) から [Q-084](261212-porter-packet-trace-discussion.md#q-084-送出上限を使わない受信側のトレースによる要求))。版 10 のそのほかの未定義の点は解決しました ([Q-063](261212-porter-packet-trace-discussion.md#q-063-相手へ抑制を要求する経路) から [Q-080](261212-porter-packet-trace-discussion.md#q-080-専用ファイル名の大文字と小文字))。 抑制と解除の使用率は [Q-060](261212-porter-packet-trace-discussion.md#q-060-送出を抑制する使用率)、[Q-061](261212-porter-packet-trace-discussion.md#q-061-送出の抑制を解除する使用率)、満杯時の優先順位は [Q-054](261212-porter-packet-trace-discussion.md#q-054-満杯時の記録の優先順位)、未対応の形式は [Q-051](261212-porter-packet-trace-discussion.md#q-051-未知の記録形式の扱い)、公開 API と命名は [Q-039](261212-porter-packet-trace-discussion.md#q-039-引数の省略と既存コードの互換性)、[Q-040](261212-porter-packet-trace-discussion.md#q-040-末尾が-jsonc-以外のファイル名)、専用ファイルの指定と権限は [Q-031](261212-porter-packet-trace-discussion.md#q-031-専用ファイルの命名)、[Q-036](261212-porter-packet-trace-discussion.md#q-036-直接開く場合の指定方法)、[Q-037](261212-porter-packet-trace-discussion.md#q-037-専用ファイルの変更権限)、現行仕様との整合は [Q-024](261212-porter-packet-trace-discussion.md#q-024-実行中の設定の読み込み元) 〜 [Q-028](261212-porter-packet-trace-discussion.md#q-028-設定ファイルを使わないサービス)、設定の変更時点は [Q-008](261212-porter-packet-trace-discussion.md#q-008-指定の手段)、形式と解析方法は [Q-018](261212-porter-packet-trace-discussion.md#q-018-出力形式) 〜 [Q-020](261212-porter-packet-trace-discussion.md#q-020-pcapng-のリンク種別) |
| 実現性・例外 | 確認済み | close の打ち切りのフラグを見る単位 (64 KiB) が決まりました (LADR-008)。close の打ち切りの方式 (最長 2 秒) が決まりました (LADR-008)。close が戻る時点と切り離したスレッドの書き出しが決まりました (LADR-008)。プロセスの終了時に残ったスレッドの扱いが決まりました (LADR-008)。CLI の再試行、対象の指定、新規作成、クリアと無効化が決まりました (LADR-005)。実装で確かめる 2 点は作業 WBS の 4.0 にあります |
| 受入条件・検証 | 確認済み | 版 14 の質問 ([Q-094](261212-porter-packet-trace-discussion.md#q-094-トレースだけで要求中の相手が送出上限にも達している場合の積算) から [Q-109](261212-porter-packet-trace-discussion.md#q-109-windows-の-ci-での-lua-の解析器の検証)) は解決しました。版 12 の質問 ([Q-085](261212-porter-packet-trace-discussion.md#q-085-close-での記録の受付終了の位置) から [Q-092](261212-porter-packet-trace-discussion.md#q-092-解析手段の形)) は解決しました。Wireshark の解析器の検証方法は [Q-093](261212-porter-packet-trace-discussion.md#q-093-wireshark-の解析器の検証方法) で決まりました。 版 10 と版 11 の回答で、抑制の理由をプロトコルで区別する形式と送信側の扱いが決まりました ([Q-081](261212-porter-packet-trace-discussion.md#q-081-抑制の理由を区別するパケットの形式) から [Q-084](261212-porter-packet-trace-discussion.md#q-084-送出上限を使わない受信側のトレースによる要求))。版 10 のそのほかの未定義の点は解決しました ([Q-063](261212-porter-packet-trace-discussion.md#q-063-相手へ抑制を要求する経路) から [Q-080](261212-porter-packet-trace-discussion.md#q-080-専用ファイル名の大文字と小文字))。 しきい値と計測開始は [Q-060](261212-porter-packet-trace-discussion.md#q-060-送出を抑制する使用率) 〜 [Q-062](261212-porter-packet-trace-discussion.md#q-062-通信中の一秒の計測開始)、停止と復旧の判定は [Q-056](261212-porter-packet-trace-discussion.md#q-056-書き出しが進まないときの扱い) 〜 [Q-059](261212-porter-packet-trace-discussion.md#q-059-記録終了の失敗の通知先)、測定条件は [Q-052](261212-porter-packet-trace-discussion.md#q-052-低下率を判定する測定条件)、[Q-053](261212-porter-packet-trace-discussion.md#q-053-性能測定での無効状態)、再送と時刻は [Q-046](261212-porter-packet-trace-discussion.md#q-046-再送の集計根拠)、[Q-047](261212-porter-packet-trace-discussion.md#q-047-観測時刻の基準)。下記の検証案と [Q-021](261212-porter-packet-trace-discussion.md#q-021-性能の受入条件) の低下率の上限を [Q-030](261212-porter-packet-trace-discussion.md#q-030-無効時に許容する低下率) で確認しました。 |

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
| [Q-094](261212-porter-packet-trace-discussion.md#q-094-トレースだけで要求中の相手が送出上限にも達している場合の積算) | トレースだけで要求中の相手が送出上限にも達している場合の積算 | 解決済み | | LADR-015 |
| [Q-095](261212-porter-packet-trace-discussion.md#q-095-トレースによる要求中の送出上限の更新) | トレースによる要求中の送出上限の更新 | 解決済み | | LADR-015 |
| [Q-096](261212-porter-packet-trace-discussion.md#q-096-トレースによる要求に載せる送出上限の値) | トレースによる要求に載せる送出上限の値 | 解決済み | | LADR-015 |
| [Q-097](261212-porter-packet-trace-discussion.md#q-097-上限なしの通知とトレースによる要求の関係) | 「上限なし」の通知とトレースによる要求の関係 | 解決済み | | LADR-015 |
| [Q-098](261212-porter-packet-trace-discussion.md#q-098-理由のバイトの不正な組み合わせの扱い) | 理由のバイトの不正な組み合わせの扱い | 解決済み | | LADR-015 |
| [Q-099](261212-porter-packet-trace-discussion.md#q-099-トレースだけの要求と監視対象の選び直し) | トレースだけの要求と監視対象の選び直し | 解決済み | | LADR-015 |
| [Q-100](261212-porter-packet-trace-discussion.md#q-100-raw-モードでのトレースによる送出の抑制) | RAW モードでのトレースによる送出の抑制 | 解決済み | | LADR-015 |
| [Q-101](261212-porter-packet-trace-discussion.md#q-101-書き出しの停滞を検出するスレッド) | 書き出しの停滞を検出するスレッド | 解決済み | | LADR-006 |
| [Q-102](261212-porter-packet-trace-discussion.md#q-102-残ったトレースのスレッドとライブラリのアンロード) | 残ったトレースのスレッドとライブラリのアンロード | 解決済み | | LADR-008 |
| [Q-103](261212-porter-packet-trace-discussion.md#q-103-cli-が置き換えたファイルの所有者と権限) | CLI が置き換えたファイルの所有者と権限 | 解決済み | | LADR-005 |
| [Q-104](261212-porter-packet-trace-discussion.md#q-104-windows-で読み取り中のファイルを置き換えられない場合) | Windows で読み取り中のファイルを置き換えられない場合 | 解決済み | | LADR-005 |
| [Q-105](261212-porter-packet-trace-discussion.md#q-105-cli-の対象の項目や専用ファイルがない場合) | CLI の対象の項目や専用ファイルがない場合 | 解決済み | | LADR-005 |
| [Q-106](261212-porter-packet-trace-discussion.md#q-106-保存世代数の実行中の変更) | 保存世代数の実行中の変更 | 解決済み | | LADR-007 |
| [Q-107](261212-porter-packet-trace-discussion.md#q-107-暗号化した制御種別の本文の表現) | 暗号化した制御種別の本文の表現 | 解決済み | | LADR-004 |
| [Q-108](261212-porter-packet-trace-discussion.md#q-108-停滞で記録を止めたときの未出力の記録) | 停滞で記録を止めたときの未出力の記録 | 解決済み | | LADR-006 |
| [Q-109](261212-porter-packet-trace-discussion.md#q-109-windows-の-ci-での-lua-の解析器の検証) | Windows の CI での Lua の解析器の検証 | 解決済み | | LADR-009 |
| [Q-110](261212-porter-packet-trace-discussion.md#q-110-cli-の置き換えの再試行の間隔) | CLI の置き換えの再試行の間隔 | 解決済み (Q-113 で解決) | Q-104、Q-105 | LADR-005 |
| [Q-111](261212-porter-packet-trace-discussion.md#q-111-cli-で変更対象の専用ファイルを指定する方法) | CLI で変更対象の専用ファイルを指定する方法 | 解決済み | Q-104、Q-105 | LADR-005 |
| [Q-112](261212-porter-packet-trace-discussion.md#q-112-サービス設定のない専用ファイルを-cli-が新規作成する場合) | サービス設定のない専用ファイルを CLI が新規作成する場合 | 解決済み | Q-104、Q-105 | LADR-005 |
| [Q-113](261212-porter-packet-trace-discussion.md#q-113-cli-の再試行の合計時間) | CLI の再試行の合計時間 | 解決済み | Q-104、Q-110 | LADR-005 |
| [Q-114](261212-porter-packet-trace-discussion.md#q-114-cli-で記録設定を取り消す操作) | CLI で記録設定を取り消す操作 | 解決済み | 対話での指示、Q-105、Q-111 | LADR-005 |
| [Q-115](261212-porter-packet-trace-discussion.md#q-115-記録設定を取り消す対象の範囲) | 記録設定を取り消す対象の範囲 | 解決済み | Q-114 | LADR-005 |
| [Q-116](261212-porter-packet-trace-discussion.md#q-116-プロセスの終了時に残ったトレースのスレッドの扱い) | プロセスの終了時に残ったトレースのスレッドの扱い | 解決済み | Q-086 | LADR-008 |
| [Q-117](261212-porter-packet-trace-discussion.md#q-117-切り離した後のスレッドの既存ログへの出力) | 切り離した後のスレッドの既存ログへの出力 | 解決済み | Q-086 | LADR-008 |
| [Q-118](261212-porter-packet-trace-discussion.md#q-118-プロセスの終了時の未出力の記録の喪失) | プロセスの終了時の未出力の記録の喪失 | 解決済み | Q-086 | LADR-008 |
| [Q-119](261212-porter-packet-trace-discussion.md#q-119-close-の期限内に書き出せない場合の手当て) | close の期限内に書き出せない場合の手当て | 解決済み | Q-086、Q-118 | LADR-008 |
| [Q-120](261212-porter-packet-trace-discussion.md#q-120-close-の期限を過ぎた後の受付済みの記録) | close の期限を過ぎた後の受付済みの記録 | 解決済み | Q-086、Q-119 | LADR-008 |
| [Q-121](261212-porter-packet-trace-discussion.md#q-121-close-が戻る時点) | close が戻る時点 | 解決済み | Q-058、Q-086、Q-120 | LADR-008 |
| [Q-122](261212-porter-packet-trace-discussion.md#q-122-close-の書き出しを-1-秒で打ち切る方式) | close の書き出しを 1 秒で打ち切る方式 | 解決済み | Q-086、Q-120、Q-121 | LADR-008 |
| [Q-123](261212-porter-packet-trace-discussion.md#q-123-打ち切りの時点で書き込みが止まっている場合の-close) | 打ち切りの時点で書き込みが止まっている場合の close | 解決済み | Q-086、Q-122 | LADR-008 |
| [Q-124](261212-porter-packet-trace-discussion.md#q-124-close-の打ち切りのフラグを見る単位) | close の打ち切りのフラグを見る単位 | 解決済み | Q-122、Q-123 | LADR-008 |
| [Q-125](261212-porter-packet-trace-discussion.md#q-125-専用ファイルの構造と項目名) | 専用ファイルの構造と項目名 | 解決済み | Q-126、Q-127、Q-128 | LADR-016 |
| [Q-126](261212-porter-packet-trace-discussion.md#q-126-記録の有効無効と詳細度の無効の関係) | 記録の有効・無効と詳細度の「無効」の関係 | 解決済み | Q-115、Q-125 | LADR-016 |
| [Q-127](261212-porter-packet-trace-discussion.md#q-127-保存先を省略した場合) | 保存先を省略した場合 | 解決済み | Q-125 | LADR-016 |
| [Q-128](261212-porter-packet-trace-discussion.md#q-128-容量の-mb-の単位) | 容量の MB の単位 | 解決済み | Q-125 | LADR-016 |
| [Q-129](261212-porter-packet-trace-discussion.md#q-129-実行中の読み直しで値の誤りがある場合) | 実行中の読み直しで値の誤りがある場合 | 解決済み | Q-027、Q-033、Q-069、Q-127、Q-130 | LADR-016 |
| [Q-130](261212-porter-packet-trace-discussion.md#q-130-ほかのサービスの記録設定の誤りの影響) | ほかのサービスの記録設定の誤りの影響 | 解決済み | Q-125、Q-129 | LADR-016 |
| [Q-131](261212-porter-packet-trace-discussion.md#q-131-記録設定の項目を省略した場合の値) | 記録設定の項目を省略した場合の値 | 解決済み | Q-125、Q-127、Q-132 | LADR-016 |
| [Q-132](261212-porter-packet-trace-discussion.md#q-132-容量と世代数の値の範囲) | 容量と世代数の値の範囲 | 解決済み | Q-129、Q-131 | LADR-016 |
| [Q-133](261212-porter-packet-trace-discussion.md#q-133-保存先の相対パスの起点) | 保存先の相対パスの起点 | 解決済み | Q-127、Q-129 | LADR-016 |
| [Q-134](261212-porter-packet-trace-discussion.md#q-134-本文を許可する制御種別の書き方) | 本文を許可する制御種別の書き方 | 解決済み | Q-125、Q-129 | LADR-016 |
| [Q-135](261212-porter-packet-trace-discussion.md#q-135-専用ファイルを変更する-cli-のコマンド名) | 専用ファイルを変更する CLI のコマンド名 | 解決済み | Q-136 | LADR-005 |
| [Q-136](261212-porter-packet-trace-discussion.md#q-136-cli-の操作と対象の指定の書き方) | CLI の操作と対象の指定の書き方 | 解決済み | Q-135、Q-137 | LADR-005 |
| [Q-137](261212-porter-packet-trace-discussion.md#q-137-cli-で値を変更する場合の値の書き方) | CLI で値を変更する場合の値の書き方 | 解決済み | Q-134、Q-136、Q-138 | LADR-005 |
| [Q-138](261212-porter-packet-trace-discussion.md#q-138-cli-が置き換える前の検査) | CLI が置き換える前の検査 | 解決済み | Q-129、Q-130、Q-137 | LADR-005 |
| [Q-139](261212-porter-packet-trace-discussion.md#q-139-cli-が専用ファイルのパスの導出と検査に使う手段) | CLI が専用ファイルのパスの導出と検査に使う手段 | 解決済み | Q-070、Q-111、Q-138 | LADR-005 |
| [Q-140](261212-porter-packet-trace-discussion.md#q-140-サービスを開くたびに出力先を分ける方法) | サービスを開くたびに出力先を分ける方法 | 解決済み | Q-141 | LADR-007 |
| [Q-141](261212-porter-packet-trace-discussion.md#q-141-保存先のディレクトリがない場合) | 保存先のディレクトリがない場合 | 解決済み | Q-140 | LADR-007 |
| [Q-142](261212-porter-packet-trace-discussion.md#q-142-容量上限を引き下げた場合に満たす上限) | 容量上限を引き下げた場合に満たす上限 | 解決済み | Q-143 | LADR-007 |
| [Q-143](261212-porter-packet-trace-discussion.md#q-143-世代の削除に失敗した場合) | 世代の削除に失敗した場合 | 解決済み | Q-142 | LADR-007 |
| [Q-144](261212-porter-packet-trace-discussion.md#q-144-通信記録の準備で資源を確保できない場合の開く処理) | 通信記録の準備で資源を確保できない場合の開く処理 | 解決済み | Q-039 | LADR-014 |
| [Q-145](261212-porter-packet-trace-discussion.md#q-145-tshark-を使うテストを動かす-ci-の-os) | tshark を使うテストを動かす CI の OS | 解決済み | なし | LADR-009 |
| [Q-146](261212-porter-packet-trace-discussion.md#q-146-必要な道具がない場合のテストのスキップの扱い) | 必要な道具がない場合のテストのスキップの扱い | 解決済み | なし | LADR-009 |
| [Q-147](261212-porter-packet-trace-discussion.md#q-147-性能の比較に使う変更前の版) | 性能の比較に使う変更前の版 | 解決済み | なし | LADR-010 |
| [Q-148](261212-porter-packet-trace-discussion.md#q-148-待っている-2-つの案件の着手の時期) | 待っている 2 つの案件の着手の時期 | 解決済み | なし | `261216-porter-send-rate-limit` の LADR-010 |
| [Q-149](261212-porter-packet-trace-discussion.md#q-149-記録の値が実際の扱いと合わない分岐の修正) | 記録の値が実際の扱いと合わない分岐の修正 | 解決済み | なし | LADR-017 |
| [Q-150](261212-porter-packet-trace-discussion.md#q-150-受け取らなかった入力の残りの分岐の記録) | 受け取らなかった入力の残りの分岐の記録 | 解決済み | Q-149 | LADR-017 |
| [Q-151](261212-porter-packet-trace-discussion.md#q-151-書き出しの停滞の後に閉じた場合の終了の理由) | 書き出しの停滞の後に閉じた場合の終了の理由 | 解決済み | Q-149 | LADR-006 |
| [Q-152](261212-porter-packet-trace-discussion.md#q-152-受け取らなかった入力の最後に残った分岐の記録) | 受け取らなかった入力の、最後に残った分岐の記録 | 解決済み | Q-150 | LADR-017 |
| [Q-153](261212-porter-packet-trace-discussion.md#q-153-認証の失敗の後の待ち時間に届いた鍵交換の記録) | 認証の失敗の後の待ち時間に届いた鍵交換の記録 | 解決済み | Q-152 | LADR-017 |
| [Q-154](261212-porter-packet-trace-discussion.md#q-154-始めていない鍵交換への応答の記録) | 始めていない鍵交換への応答の記録 | 解決済み | Q-152 | LADR-017 |
| [Q-155](261212-porter-packet-trace-discussion.md#q-155-tcp-の前の接続が残っている間に届いた鍵交換の記録) | TCP の前の接続が残っている間に届いた鍵交換の記録 | 解決済み | Q-152 | LADR-017 |
| [Q-156](261212-porter-packet-trace-discussion.md#q-156-鍵交換を始めない側で使わなかったパケットの記録) | 鍵交換を始めない側で使わなかったパケットの記録 | 解決済み | Q-154 | LADR-017 |
| [Q-157](261212-porter-packet-trace-discussion.md#q-157-役割や通信種別で使わない鍵のパケットの記録) | 役割や通信種別で使わない鍵のパケットの記録 | 解決済み | Q-152 | LADR-017 |
| [Q-158](261212-porter-packet-trace-discussion.md#q-158-鍵の計算と鍵交換の途中でのメモリ不足の記録) | 鍵の計算と鍵交換の途中でのメモリ不足の記録 | 解決済み | Q-152 | LADR-017 |
| [Q-159](261212-porter-packet-trace-discussion.md#q-159-受信を止める途中で処理しなかったフレームの記録) | 受信を止める途中で処理しなかったフレームの記録 | 解決済み | Q-152 | LADR-017 |
| [Q-160](261212-porter-packet-trace-discussion.md#q-160-専用ファイルの誤りを表示するときのファイル名) | 専用ファイルの誤りを表示するときのファイル名 | 解決済み | なし | LADR-018 |

## 対象成果物と合意版

最終決定事項 (最終仕様) の設計書: `261212-porter-packet-trace-design.md`

検討用 Markdown の合意版 (第 1 ゲート): 版 30

最終仕様 (design.md) の合意版 (第 2 ゲート): 前提合意版 22 で承認済み (2026-12-13 10:45:19 JST)。前提合意版 26 の改訂部分を 2026-12-14 07:43:09 JST に、前提合意版 28 の改訂部分を 2026-12-15 05:17:36 JST に、前提合意版 30 の改訂部分を 2026-12-15 05:34:42 JST に、前提合意版 38 の改訂部分を 2026-12-25 07:00:24 JST に、前提合意版 45 の改訂部分を 2026-12-25 15:08:37 JST に、前提合意版 47 の改訂部分を 2026-12-26 00:14:40 JST に、前提合意版 49 の改訂部分を 2026-12-26 07:47:35 JST に承認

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

### 最終仕様の改訂で反映する修正

版 14 の質問と並行して、改訂した最終仕様のレビューで見つかった、質問なしで反映できる修正を記録します。第 1 ゲートを再び通過した後、最終仕様の改訂で反映します。

対象: `app/porter/docs/prompts/current/261212-porter-packet-trace-design.md` (行番号は 2026-12-13 08:07:48 JST 版)  
出典の記号 (A-1、B-1、C-1 など) は Fable のレビュー (2026-12-13 08:2x JST、セッションの一時ファイル) の指摘番号です。  
Q-094〜Q-109 の回答で文言が変わる箇所は、各項目の「依存」に書いています。依存がある項目は、回答の後に反映してください。

#### F-01 性能の判定の基準 (A-5、B-10)

依存: なし

design:261 を置き換えます。

```markdown
| 判定する 4 条件 | p1 (UDP) と p5 (TCP、`--tcp-type oneway`) のそれぞれで、変更後の実行ファイルを、専用ファイルのパスを指定しない場合と、記録を無効にした専用ファイルを監視している場合で測ります。 |
| 比べる基準 | 変更前の実行ファイルの同じ通信条件 (p1 または p5) の値です。変更前の実行ファイルには専用ファイルのパスを渡す引数がないため、基準は通信条件ごとに 1 つです。 |
```

design:263 を置き換えます (件数ではなく区間の長さで定めます。Q-075 の Context の「1 回の測定区間を数秒以上」に合わせます)。

```markdown
| 区間の長さ | `--runs 10` とし、`--count` は、変更前の実行ファイルで各回の測定区間が 3 秒以上になる件数を、OS と通信条件ごとに事前確認で決めます (100,000 件から始め、不足する場合は増やします)。決めた件数を、その OS と通信条件のすべての測定で使います。 |
```

design:265 を置き換えます。

```markdown
| ばらつきの事前確認 | 判定の前に、変更前の実行ファイルを 2 つの版の名前で交互に実行し、通信条件 (p1 と p5) ごとの中央値の差が 1% 以下で、各版の最大が最小の 3 倍以下であることを確かめます。 |
```

design:266 を置き換えます。

```markdown
| 合格 | 4 条件のすべてで、変更後のスループットの中央値が、変更前の同じ通信条件の中央値の 97% 以上であること |
```

design:267 を置き換えます。

```markdown
| 再測定の上限 | 事前確認を満たさない場合と、いずれかの条件の判定が 96% 以上 98% 未満に入る場合は、その OS の全条件を同じ手順で測り直します。測り直しは、事前確認と判定を合わせて OS ごとに 3 回までです。合否は最後に測った回の値だけで決め、以前の回の値と混ぜません。3 回測り直しても事前確認を満たさない場合、または判定が 96% 以上 98% 未満に入る場合は、全回の結果を報告して扱いを確認します。 |
```

design:231 を置き換えます。

```markdown
| `prod/src/cmd/porter-bench/`、`bin/porter_bench_ab.py`、`bin_test/test_porter_bench.py`、`docs/performance-measurement.md` | porter-bench に専用ファイルのパスを渡す引数を加えます。`porter_bench_ab.py` に、版ごとに追加の引数を指定する機能と、件数と回数を指定する機能を加え、テストと手順書を同期します。 |
```

#### F-02 相手への要求の範囲 (C-2、B-4)

依存: RAW モードの行は Q-100。下の文言は Q-100 が A の場合です。B の場合は、RAW モードの行の「ローカルの送出の抑制」を「行わない」にします。

design:115 の動作の欄を置き換えます。

```markdown
新しい DATA の送出を抑制し、要求を送れる相手にはトレースを理由とする抑制を要求します (次の表)。書き出しの停滞時間の計測を始めます。
```

design:123 の「相手への抑制要求が使えない経路 (RAW モード) や、要求が届くまでの通信も考慮します。」を削除し、design:123 の段落の後に次を加えます。

```markdown
Table: 通信種別と役割ごとの抑制の範囲

| 通信種別と役割 | ローカルの新しい DATA の送出の抑制 | 相手への抑制の要求 |
| --- | --- | --- |
| `unicast`、`multicast`、`broadcast`、`tcp` の送信側 | 行う | 行わない (要求は受信側から送信側への向きだけです) |
| `unicast`、`multicast`、`broadcast`、`tcp` の受信側 | 対象なし (DATA を送出しません) | 行う |
| `unicast_bidir`、`unicast_bidir_n1` (サーバーとクライアント)、`tcp_bidir` | 行う | 行う (`unicast_bidir_n1` のサーバーは全ピアへ要求します) |
| RAW モードの送信側 | 行う | 行わない (フロー制御の対象外です) |
| RAW モードの受信側 | 対象なし | 行わない |

相手への要求を行わない経路と、要求が相手に届くまでの間は、空きに収まらない記録を欠落として数えます。
```

#### F-03 「必ず検出」の表現 (C-1)

依存: なし

design:55 を置き換えます。

```markdown
> 更新時刻、サイズ、識別子が同じまま同じ秒の内に編集し直した場合は、変更を検出しません。CLI はファイルを置き換えるため、通常は識別子が変わり、変更を検出できます。
```

#### F-04 「1 回だけ」の範囲と、導いたパスが長すぎる場合 (C-7)

依存: なし

design:62 の動作の欄を置き換えます。

```markdown
サービスを開くことは成功させ、記録は始めず、理由を既存ログに残します。同じ内容のまま解析できない間は、1 回だけ残します。専用ファイルが変わっても解析できない場合は、変わるたびに 1 回残します。
```

design:44 の後に加えます。

```markdown
サービス設定から導いた専用ファイルのパスが OS の扱える長さを超える場合は、サービスを開くことを成功させ、トレースを利用せず、理由を既存ログに 1 回残します。
```

design:41 の「OS が扱えない長さのパス」を置き換えます。

```markdown
| 空文字列、cplat のパスの上限 (両 OS 共通の定数) を超える長さのパス | 呼び出し方の誤りとして `POTR_ERR_INVALID_ARGUMENT` を返し、サービスを開きません。 |
```

注: cplat に該当する定数があるかは未確認です。なければ、この案件で上限の値を定めて config.md と api.md に書いてください。

#### F-05 記録設定の共有の制約 (1.2 の表)

依存: なし

design:32 の末尾に加えます。

```markdown
送信側だけ、受信側だけを記録する設定はできません。この制約を [構成ファイルの仕様](../../config.md) に記載します。
```

#### F-06 速い経路と資源の解放の順序 (B-5)

依存: なし

design:127 を置き換えます。

```markdown
相手への要求に使う資源 (フロー制御の容量を設定していない受信側を含む) は、記録を有効にした時点で作り、無効にした時点で解放します。記録が無効のときは、容量が 0 の経路の速い経路を外れません。このため、受信側が速い経路を通るかどうかは、サービスを開く時点では固定せず、記録の有効・無効に合わせて実行中に切り替わります。

記録の無効化、停滞による記録の停止、設定の猶予切れによる停止では、次の順に処理します。

1. トレースによる抑制を解除します。相手へ要求中であれば、解除 (ほかの理由が残る場合は、その理由だけの要求) を送ります。
2. 受信スレッドと送信スレッドが資源を参照しなくなったことを確かめてから、資源を解放します。

資源を作れなかった場合は、記録を開始せず、理由を既存ログに残します。
```

#### F-07 0x80 を立てる条件と、送出上限の欄 (B-1)

依存: 「送出上限を使う受信側が載せる値」は Q-096。下の最後の文は Q-096 が A の場合です。

design:149 を置き換えます。

```markdown
受信側は、載せる送出上限がない場合に `0x80` を立て、送出上限の欄を 0 にします。該当するのは次の場合です。送信側は `0x80` が立ったパケットでは送出上限を上書きしません。

- 送出上限を使わない受信側 (容量が 0 で、OS の受信バッファーに基づく送出上限も使わない受信側) の、トレースによる要求と解除。この条件に当たる `multicast` と `broadcast` の受信者は、ほかのフロー制御パケットを送出しませんが、トレースによる要求と解除は送出します。
- 送出上限を使う受信側で、次に受信する通番がまだ分からない時点 (DATA を 1 件も受けていない時点) の、トレースによる要求と解除。

それ以外の受信側は、トレースの理由によらず、従来の式で計算した送出上限を載せます。`multicast` と `broadcast` の監視対象でない受信者が載せた値を送信者が使わないことは、従来どおりです。
```

design:142 の後 (コード ブロックの内側) に加えます。

```text
理由を増やす場合は、プロトコルの版を上げる
```

#### F-08 送信側の扱いの補足 (C-9、C-5、B-3 の一部)

依存: 1 つ目は Q-094 (A の場合の文言)。2 つ目以降は依存なし。

design:156 の表の後に加えます。

```markdown
- 有効な要求の理由がトレースだけの間は、その相手が送出上限に達していても、積算を据え置き、「全体が遅い間」の判定の数に含めません。
- 除外している受信者からの要求は、理由によらず、止める判定に使いません (従来どおり)。
- 逆方向の DATA に載る送出上限 (`POTR_FLAG_SEND_LIMIT`) は、送出上限だけを更新し、要求の期限と理由の組を変えません。
- 相手のセッションが変わった場合、相手を切断と判定した場合、TCP の再接続の場合は、要求と送出上限に加えて、理由の組も未通知へ戻します。

> [!NOTE]
> 理由の組の変化 (容量とトレースの両方から、トレースだけへ) を運ぶパケットが失われた場合、送信側は次の要求の再送 (既定 200 ms、`multicast` と `broadcast` は 200〜300 ms) まで、古い理由の組で積算を続けます。解除が失われた場合は、要求の有効期限まで、最後に受けた理由の組で扱います。
```

#### F-09 所有者だけの作成の確認 (B-8)

依存: なし

design:167〜171 の箇条書きを置き換えます (172 は残します)。

```markdown
- `cplat_file_open()` のフラグに `CPLAT_FILE_OPEN_OWNER_ONLY` を加えます。`CPLAT_FILE_OPEN_CREATE_NEW` と組み合わせて新規作成するときに、作成と同時に権限を設定します。`CPLAT_FILE_OPEN_CREATE_NEW` なしで指定した場合は、`CPLAT_ERR_INVALID_ARGUMENT` を返します。
- Linux では、モード 0600 で作成します (umask で緩まないことを確かめます)。
- Windows では、継承を止めた DACL に、実行ユーザー、Administrators、SYSTEM だけを許可して作成します。
- 「実行ユーザーだけが読める」は、実行ユーザーと OS の管理者 (Linux の root、Windows の Administrators と SYSTEM) だけが読めることと定義します。
- 作成の後に、権限が実際に設定されたことを確かめます (Linux は作成したファイルのモード、Windows は保存先のボリュームがアクセス許可を保持できること)。権限を保持できないファイル システムでは、作成の呼び出しが成功しても権限が付かないためです。
- 権限を設定できない場合、または確かめられない場合は、作成したファイルを削除し、失敗を返します。porter は記録を開始せず、理由を既存ログに残します。
```

design:223 を置き換えます。

```markdown
| `app/cplat` の `prod/include/cplat/crt/file.h`、実装、`mock_cplat`、testfw の mock、テスト、`docs/api-cheatsheet.md`、`docs/functional-spec/` | `CPLAT_FILE_OPEN_OWNER_ONLY` を加え、両 OS の権限の設定、作成後の確認、失敗の経路を検証します。API の逆引きと機能仕様 (プラットフォーム差) を同期します。 |
```

注: Q-102 が A、Q-103 が A の場合は、この行に cplat の部品 (ライブラリの保持、所有者と権限の引き継ぎ) を加えます。

#### F-10 通常の close ではスレッドの終了を待つ (B-7、C-6)

依存: IMPORTANT の最後の 2 文は Q-102。下の文言は Q-102 の回答の前の暫定で、「アンロードの制約」の文だけを回答に合わせて差し替えます。

design:187 の末尾に加えます。

```markdown
close は、この期限までトレースのスレッドの終了を待ちます。期限までに終わった場合は、従来の規則どおり、スレッドの終了後に資源を解放します。
```

design:192 を置き換えます。

```markdown
> トレースのスレッドは、期限までに終わらなかった場合に限り、サービス資源を「使う全スレッドの終了を待ってから解放する」既存の規則の例外になります。この場合、close はスレッドを切り離し、トレースのスレッドが使う資源 (未出力の記録、記録ファイル、専用ファイルのパス) の所有をスレッドへ移します。スレッドは、切り離された後はコンテキストを参照せず、書き込みが戻った後に自分の資源を解放して終わります。出力先が止まったままサービスの開閉を繰り返すと、残ったスレッドと未出力の記録 (1 本あたり最大でメモリの上限まで) が累積します。(アンロードの制約の文: Q-102 の回答に合わせる。) この所有と制約を [アーキテクチャー](../../architecture.md) の「サービス資源の所有権と解放条件」と [API](../../api.md) に記載します。
```

design:189 の「期限を過ぎても書き込みが戻らない場合」を「期限を過ぎても、書き込み、専用ファイルの読み取り、記録ファイルの作成や削除が戻らない場合」に置き換えます。

#### F-11 受入条件の表 (B-11)

依存: 「Lua の解析器」の行の Windows の扱いは Q-109 (下の文言は A の場合)。

design:243 を置き換えます。

```markdown
| 複数経路、再送、検証失敗 | 既知の手順で送受信した記録の、経路、セッション、両通番、再送の印、破棄理由が期待値に一致する。UTC と経過時間が、手順の前後に取得した時刻の範囲に入る。 |
```

design:245 の「長すぎるパス、」の後に「サービス設定から導いたパスが長すぎる場合、専用ファイルを含む構成の検査 (`potr_config_validate_file()` と porter-config-check)、」を加えます。

design:246 の末尾に加えます。

```markdown
`potr_service_close()` の開始後は抑制を無視し、あふれた記録を欠落として数える。記録が無効のときは、相手への要求に使う資源を作らない。
```

design:247 の末尾に加えます。

```markdown
版 5 のパケットと、理由のバイトがない 5 バイトの要求と解除を破棄する。
```

design:249 を置き換えます。

```markdown
| ファイル管理 | 所有者だけの権限 (両 OS)、権限を設定できない場合と確かめられない場合に記録しないこと、同名ファイル、保存先変更、上限引き下げを検証し、管理外のファイルを変更しない。世代の切り替えと削除は、小さい容量と世代数を設定して検証する。既定値 (64 MB、10 世代) は、設定を省略したときに適用される値で検証する。 |
```

design:250 を置き換えます。

```markdown
| 終了と解析 | FIN と FIN_ACK の記録、実行中の無効化で受付済みの記録を書き出してから閉じること、受付終了から 1 秒の期限、期限内に終わった場合に close がスレッドの終了を待つこと、期限後に close が戻ること、破損した末尾、未対応の版、連結と展開を検証する。残ったスレッドは、mock で止めた書き込みを再開させ、スレッドの終了と、記録ファイルのクローズおよびメモリの解放の呼び出しを確かめる。同じ手順で両 OS が作成した記録を、どちらの OS の Python のスクリプトでも読め、時刻、アドレス、ポート以外の出力が一致する。 |
```

design:251 を置き換えます。

```markdown
| Lua の解析器 | 記録形式の仕様に定める全項目について、`tshark` で読み込んだ値が Python のスクリプトの出力と一致する (Windows で作成した記録のサンプルを含む)。`tshark` がない環境では各テストをスキップし、テスト全体を失敗にしない。Linux の CI では、テストのログのスキップ件数が 0 であることを確かめる。 |
```

design:251 の後に行を加えます。

```markdown
| 異常の通知先 | 設定の読み込み失敗、記録の停止と再開、出力障害、記録の終了の失敗のそれぞれで、既存ログに記録され、利用者のコールバック、イベント、通信 API の戻り値が変わらない。 |
| 版の相互接続 | 版 6 どうしで、Windows と WSL の相互接続の確認 (`bin/interop_matrix.py`) が通る。 |
```

注: 「相手への抑制要求」の行 (design:247) には、Q-094、Q-097、Q-098、Q-099 の回答に対応する検証を、回答の後に加えてください。

#### F-12 成果物の表への追加 (C-8)

依存: なし

design:226 を置き換えます。

```markdown
| `docs/protocol.md`、`prod/include/porter/porter_const.h`、フロー制御の実装、`docs/interop-test.md` | プロトコルの版 6、理由の 1 バイト、受信側の送出の規則、送信側の積算の扱い、送出上限を運ばない印を実装し、仕様に記載します。相互接続の確認は、両側を版 6 でビルドして行います。 |
```

design:227 の「抑制理由の分離、」の後に「速い経路の切り替え、」を加えます。

#### F-13 記録中の報告の条件 (C-11)

依存: なし

design:269 を置き換えます。

```markdown
記録中は、p1 と p5 のそれぞれで、メタデータのみ、先頭 64 バイト、全文の各詳細度のスループット、保存件数、欠落件数と欠落率を報告します。合否は判定しません。
```

#### 質問の回答を待つ箇所 (ここでは文言を示さないもの)

Table: 回答を待つ箇所

| design | 内容 | 質問 |
| --- | --- | --- |
| 147〜156 | 送出上限に達した相手の積算、要求中の更新、載せる値 | Q-094、Q-095、Q-096 |
| 144〜149 | 上限なしと要求の関係、不正な組み合わせの破棄 | Q-097、Q-098 |
| 156 の後 | 監視対象の選び直し | Q-099 |
| 119、48 | 停滞を検出するスレッド | Q-101 |
| 192 | アンロードの制約 | Q-102 |
| 74〜76 | CLI の所有者と権限、Windows の再試行、不足分の追加 | Q-103、Q-104、Q-105 |
| 50、179 | 世代数の実行中の変更 | Q-106 |
| 101〜103 | 制御種別の本文の表現 | Q-107 |
| 119、183 | 停滞で止めたときの未出力分 | Q-108 |
| 230、251 | Windows のランナーの `tshark` | Q-109 |

#### 確認できていない点

- 再送の DATA を平文で記録できるか (送信ウィンドウが保持する本文の形) は、実装を読んでいません。記録できない場合は、design:101 の「本文の対象は DATA とその再送」に、平文の指定のときの再送の扱いを加える必要があります。実装の着手前の調査の項目にしてください。
- F-04 の cplat のパスの上限の定数、F-13 の「先頭 64 バイト」(`--bytes 64` に合わせた値) は提案です。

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
| 2026-12-13 08:21:14 | 版 14 の質問の作成と第 1 ゲートの取り消し | 改訂した最終仕様のレビューの指摘のうち判断が要る点を、Q-094 から Q-109 の 16 件にしました。未解決の Q ができたため、版 13 での第 1 ゲートの通過を取り消しました。質問なしで反映できる修正 13 件は「最終仕様の改訂で反映する修正」に記録しました |
| 2026-12-13 08:35:39 | 版 14 の回答の検証と第 1 ゲートの通過 | Q-094 から Q-109 の回答 (2026-12-13 08:28:39 JST 保存) を検証し、すべて解決済みにしました。Q-100 は B (RAW モードはトレースによる抑制の対象外) で、ほかは推奨の A でした。未解決の Q と観点がなくなったため第 1 ゲートを通過とし、版 14 を合意版として最終仕様の改訂に着手しました |
| 2026-12-13 08:39:56 | 最終仕様の改訂と版 15 の質問 | Fable が版 14 の回答と修正 13 件を最終仕様に反映しました。回答から一意に決まらない点のうち、CLI の再試行の間隔、対象の指定、引き継ぎ元のない新規作成を Q-110 から Q-112 にし、第 1 ゲートの通過を取り消しました。実装で確かめる 2 点は作業 WBS の 4.0 に置きました |
| 2026-12-13 08:45:59 | 版 15 の回答の検証と版 16 の質問 | Q-110 から Q-112 の回答 (2026-12-13 08:43:20 JST 保存) を検証しました。Q-111 は C、Q-112 は A で解決しました。Q-110 の補足 (初回と 3 秒間隔で 2 回の再試行) が Q-104 の「合計 1 秒まで」と食い違うため Q-113 にしました。対話で、CLI でサービスを指定して記録設定をクリアまたは無効化する機能の追加の指示を受け、Q-114 と Q-115 にしました。P04 の Q-034 と Q-035 は未回答でした |
| 2026-12-13 08:56:14 | 版 16 の回答の検証、第 1 ゲートの通過、最終仕様の改訂 | Q-113 から Q-115 の回答 (2026-12-13 08:54:39 JST 保存) を検証し、すべて解決済みにしました。Q-110 も解決しました。第 1 ゲートを通過とし、版 15 と版 16 の回答を最終仕様に反映して、前提合意版を 16 にしました。第 2 ゲートの承認を依頼します |
| 2026-12-13 09:14 | 第 2 ゲートの通過 | ユーザーの指示 (「送受信トレースの最終仕様を承認。」、2026-12-13 09:14:22 JST に受領) で、前提合意版 16 の最終仕様が承認されました。作業 4.0 (着手前の確認) に着手しました |
| 2026-12-13 09:16 | 着手前の確認の委譲 | 作業 4.0 の 2 点 (再送の DATA の平文の記録、Linux で切り離したスレッドが残るプロセスの終了) の調査を Fable に依頼しました (読み取りと scratchpad での実験だけ) |
| 2026-12-13 09:18 | 着手前の確認の結果と版 17 の質問 | Fable の調査の結果、再送の DATA は封緘の前の平文で記録でき、仕様の変更は不要でした。Linux で切り離したスレッドが残ったままプロセスが終了する場合は、最終仕様に扱いがなく、実験で解放済みのメモリの参照が起きました。Q-116 から Q-118 を追加し、作業 4.0 をブロック中にしました。回答の後に最終仕様を改め、承認を受け直します |
| 2026-12-13 09:27 | 版 17 の回答の反映と再承認の依頼 | Q-116 から Q-118 (いずれも A) の回答 (2026-12-13 09:25:36 JST 保存) を検証して解決済みにし、最終仕様を前提合意版 17 に改めました (切り離した後のスレッドの資源、プロセスの終了時の扱い、検証と文書)。承認済みの最終仕様を変えたため、再承認を依頼します |
| 2026-12-13 09:36 | 対話での質問と版 18 の質問 | ユーザーから、正常に close した直後の exit で記録がすべて出力されるかの質問と、待ち合わせが要るなら手当てがあったほうがよいとの意見を受けました。最終仕様では close が書き出しを待つため原則すべて出力されますが、1 秒の期限に届かない場合があるため、手当ての要否を Q-119 にしました |
| 2026-12-13 09:42 | 版 18 の回答の検証と版 19 の質問 | Q-119 は A (手当てを設けず制約として記載) で、補足に「1 秒で打ち切った場合は、その旨を通信トレースに残せると良い」とありました。切り離した後のスレッドが残りの記録を書き出すかが未定のため、Q-120 を追加し、Q-119 を未解決にしました |
| 2026-12-13 09:45 | 版 19 の回答の検証と版 20 の質問 | Q-120 は A で、補足に「残りの受付済みの記録を最後まで書き出してから close の関数の制御が返るという理解で良いか」とありました。A では close は 1 秒で戻るため食い違います。Q-120 を未解決にし、close が戻る時点を Q-121 で確認します |
| 2026-12-13 09:49 | 版 20 の回答の検証と最終仕様の改訂 | Q-121 は B (書き出しが進む間は待ち、1 秒間進まなければ戻る) で、Q-119 と Q-120 の食い違いも解消しました (2026-12-13 09:48:05 JST 保存)。第 1 ゲートを通過とし、最終仕様を前提合意版 20 に改めました (close の待ち方、切り離したスレッドの書き出しと集計、検証と文書)。LADR-008 の決定に残っていた古い記述 (アンロードの前に残ったスレッドを待つ) も整理しました |
| 2026-12-13 10:23 | 対話での提案と版 21 の質問 | ユーザーから、close の 1 秒後にフラグを立て、書き出しのスレッドが残りを捨てて件数だけを残し、close を約 1 秒で戻す方式の提案を受けました。採否を Q-122、書き込みが止まっている場合の扱いを Q-123 にし、第 1 ゲートの通過を取り消しました |
| 2026-12-13 10:29 | 版 21 の回答の検証と最終仕様の改訂 | Q-122 は A (1 秒で打ち切り、残りを捨てて件数を残す)、Q-123 は B (補足: プラス 1 秒程度待つ。最長 2 秒) でした (2026-12-13 10:28:52 JST 保存)。第 1 ゲートを通過とし、最終仕様を前提合意版 21 に改めました |
| 2026-12-13 10:36 | close の方式の見解と版 22 の質問 | ユーザーの求めで close の方式への見解を示しました (欠けるのは終了の直前の記録であること、フラグを見る単位、複数のサービスを閉じる場合の合計)。指示により、フラグを見る単位を Q-124 にし、複数のサービスを閉じる場合の記載を決定として最終仕様と LADR-008 に反映しました |
| 2026-12-13 10:39 | 版 22 の回答の検証と最終仕様の改訂 | Q-124 は B (64 KiB までまとめて書き込み、そのたびにフラグを見る) で、補足の実装の想定とも一致しました (2026-12-13 10:39:07 JST 保存)。第 1 ゲートを通過とし、最終仕様を前提合意版 22 に改めました |
| 2026-12-13 10:45 | 第 2 ゲートの再承認 | ユーザーの指示 (「送受信トレースの最終仕様 (前提合意版 22) を承認します。」、2026-12-13 10:45:19 JST に受領) で、前提合意版 22 の最終仕様が承認されました。P04 が cplat の段階 4 から 6 を進めているため、cplat と porter のビルドを伴う作業は P04 の cplat の段階の後に順に行い、ビルドを伴わない文書の作業 (4.1) から着手します |
| 2026-12-13 10:45 | 作業 WBS の見直し | 最終仕様の成果物の表に合わせ、プロトコルの版 6 (4.2b)、cplat の 3 つの部品 (4.2c。P04 の cplat の段階の後)、CI のコンテナーへの tshark の追加 (4.6a) を加え、4.10 に porter-bench の変更を明記しました。4.1 を kiro-cli (auto) に依頼しました |
| 2026-12-14 06:18 | 4.2 の着手と版 23 の質問 | 作業 WBS の 4.2 を kiro-cli (opus) に依頼しました。仮の実装 (専用ファイルのパスの導出と解析、構成の検査への組み込み、`docs/config.md`、サンプル、テスト 29 件) の確認で、専用ファイルの構造と項目名、有効・無効と詳細度の関係、保存先の省略時の扱い、MB の単位が最終仕様で決まっていないことが分かりました。仮の実装はコミットせず、版 23 の質問 (Q-125 から Q-128) にしました |
| 2026-12-14 07:24 | 版 23 の回答の検証と版 24 の質問 | Q-125 から Q-128 は推奨どおりで、Q-125 の補足 (専用ファイルを JSONC とし、サンプルを残す) を含めて解決済みとし、LADR-016 に記録しました (回答は 2026-12-14 07:21:37 JST 保存)。検証で、実行中の読み直しで値の誤りがある場合の扱いが最終仕様から一意に決まらないことが分かり、版 24 の質問 (Q-129、Q-130) にしました |
| 2026-12-14 07:30 | 版 24 の回答の検証と版 25 の質問 | Q-129 と Q-130 は推奨どおりで、Q-130 の補足 (サービスにたどり着けない形式の不良はファイル全体の不良) も質問の想定と一致したため解決済みとし、LADR-016 に加えました (回答は 2026-12-14 07:27:20 JST 保存)。最終仕様に項目の表を書くために見直し、省略時の値、値の範囲、保存先の相対パス、本文を許可する種別の書き方が未定であることが分かり、版 25 の質問 (Q-131 から Q-134) にしました |
| 2026-12-14 07:30 | 残課題の記録 | ユーザーの指示により、保存先のディスクの空き容量の監視 (cplat の空き容量の取得 API と、それを使うしきい値の監視) を残課題一覧の BL-001 に記録しました |
| 2026-12-14 07:37 | 版 25 の回答の検証と第 1 ゲートの通過 | Q-131 は C (案 A の表で `enabled` の省略時を `true`)、Q-132 から Q-134 は A でした (2026-12-14 07:35:49 JST 保存)。Q-004 (設定のない利用者は記録しない) と矛盾しないことを確かめて解決済みとし、LADR-016 に加えました。未解決の Q と観点がないため第 1 ゲートを通過とし、版 26 を合意版にしました |
| 2026-12-14 07:37 | 最終仕様の改訂 | 合意版 26 に基づき、最終仕様に「専用ファイルの形式と項目」の節を加え、状態の表、詳細度の表、容量の表記 (MiB)、検証方法を改めました。改訂部分の承認 (3.5) を求めます |
| 2026-12-14 07:43 | 第 2 ゲートの再承認 | 前提合意版 26 の改訂部分が承認されました。4.2 を再開し、仮の実装を最終仕様に合わせて直します |
| 2026-12-14 07:49 | cplat の絶対パスの判定の追加 | 4.2 で `output_dir` の絶対パスの判定に使う関数が cplat にないことが分かり、ユーザーの指示 (「絶対パス判定関数を cplat に追加する方向で進めて」) で 4.2d を加え、最終仕様の成果物の表に cplat の行を加えました。4.2d を kiro-cli (opus) に依頼しました。4.2 の仮の実装は、`enabled` の省略時の値、範囲、必須の項目、`allow_body_types` の重複、サンプル、`docs/config.md` を直し、configTraceTest の 38 件が成功しました |
| 2026-12-14 09:20 | 4.2d の受領と 4.2 への組み込み | kiro-cli (opus) が `cplat_path_is_absolute()` を加えました (pathNameTest の Linux 分が成功、exportTest、mock_cplat の作成)。`output_dir` の検査に組み込み、相対パスを値の誤りとしました。見本の `output_dir` は OS で形式が異なるため、注釈に Linux と Windows の例を書く形にしました。configTraceTest にエビデンスのタグを付け、絶対パスのテスト 3 件を加えて 41 件が成功しました |
| 2026-12-14 09:55 | 4.2d の完了 | Windows 側のセッションで、pathNameTest (pathIsAbsoluteTest の Windows 分 18 件を含む 77 件)、exportTest、porter の configTraceTest (41 件)、potrConfigValidateFileTest、configFileLoadTest、porter-config-checkTest が成功し、`.warn` は空でした。4.2d を完了にしました。4.2 は CI 49184470061 の結果を待ちます |
| 2026-12-14 14:22 | CI 49184470061 の失敗 | 3 つのジョブが失敗しましたが、どれも 4.2 の変更とは関係しません。Windows は、実行環境とサーバーの通信が途絶えて途中で止まりました。ol10 は、cplat の ipcClientTest の 1 件が終了処理で異常終了しました (同じテストは ol8 と ol9 で成功)。ol8 は、makefw の test_app_compile_budget の 1 件が失敗しました (時間に依存する検査)。porter のテストは ol8 と ol9 で成功しました。同じ変更を含む CI 49206141673 の結果で 4.2 を判断します |
| 2026-12-14 17:03 | 4.2 の完了と 4.2a の着手 | 同じ変更を含む CI 49206141673 は全ジョブが成功し (ol10 の ipcClientTest も成功)、注釈と警告のアーティファクトはありませんでした。4.2 を完了にし、4.2a に着手しました |
| 2026-12-14 17:05 | 作業の順序の見直しと 4.2c の着手 | 4.2a の CLI は 4.2c の所有者と権限の引き継ぎを、定期確認は 4.3 のトレースのスレッドを使うため、4.2c を先に行います。P04 の段階 4 から 6 は完了しています。3 つの API の名前と形 (`CPLAT_FILE_OPEN_OWNER_ONLY`、`cplat_file_copy_security()`、作成する側が参照を取り、終了時に cplat が手放す `cplat_thread_create_holding_module()`) を決め、kiro-cli (opus) に依頼しました |
| 2026-12-14 18:31 | 4.2c の実装の受領と見直し | kiro-cli (opus) が 3 つの API、mock_cplat、exportTest、api-cheatsheet、機能仕様 (CPLAT-CRT-FUNC-009、010、CPLAT-SYNC-FUNC-012) を加えました (Linux の cplat と exportTest が成功)。単体テストと testfw の mock は未作成でした。見直しで、Linux の権限を umask によらず 0600 にそろえる、Windows の DACL を実行ユーザーの SID で作り読み直して確かめる、Windows の引き継ぎにグループと継承の保護を加える、Linux の参照の保持に `RTLD_NOLOAD` を付けて実行ファイル本体でも成功させる、を直しました。参照を保持するライブラリは、引数を増やさず、スレッド関数を含むライブラリとしました。`OWNER_ONLY` は `CREATE_NEW` との併用を必須にしました (記録ファイルは常に新規に作るため)。testfw の mock と単体テストを kiro-cli (opus) に依頼しました |
| 2026-12-14 19:35 | 4.2c の実装の完了と Windows の確認の依頼 | kiro-cli (opus) が testfw の mock (fchmod、chmod、chown) と、失敗の経路のテスト 15 件を加えました。成功の経路のテスト (umask によらず 0600、`CREATE_NEW` の必須、権限の引き継ぎ、引き継ぎ元がない場合、スレッドの実行と参照の解放、実行ファイル本体の関数、detach) と、Windows の実物のテスト (DACL の保護と 3 つの ACE、DACL の引き継ぎ、スレッドの join と detach) を加えました。Windows で DACL を読み直すため、`READ_CONTROL` を加えました。Linux の fileTest、syncTest、exportTest が成功し、`.warn` は空です。Windows の確認を Windows 側のセッションに依頼し、CI を起動します |
| 2026-12-14 20:36 | 4.2c の Windows の確認 (1 回目) | Windows 側のセッションで、cplat、mock_cplat、testfw、exportTest が成功しました。実機では、一般ユーザーで作ったファイルの DACL が継承しない設定で許可が 3 つだけであること、DACL の引き継ぎ、DLL を手放してもスレッドが最後まで動くこと (`cplat_thread_create` ではアクセス違反で落ちる) を確かめました。Windows のテストの include が `byte` のあいまいさでコンパイル エラーになり、`FreeLibraryAndExitThread` の後の `return` が C4702 になったため直し (app/cplat 41d81ea9)、CI 49266563754 を取り消して修正後の CI を起動し、Windows での再確認を依頼しました。昇格したプロセスでの DACL の確認はユーザーに依頼します |
| 2026-12-14 20:45 | 4.2c の Windows の確認 (2 回目) と昇格したプロセスの確認 | 2 回目の確認で、コンパイル エラーと C4702 は解消し、syncTest は全件成功しました。fileTest の `copy_security_copies_protected_dacl` が、実行ユーザーに変更 (M) の権利しかないディレクトリで失敗しました。所有者とグループは同じ値でも指定すると WRITE_OWNER が要るためで、異なる場合だけ指定するよう直しました (app/cplat 7d049f59)。ユーザーが昇格したプロセスで OWNER_ONLY のファイルを作り、所有者が `BUILTIN\Administrators` になっても、許可が SYSTEM、Administrators、実行ユーザーの 3 つだけで、継承の印がないことを確かめました |
| 2026-12-14 20:48 | 4.2c の Windows の確認 (3 回目) | 権限の引き継ぎの修正の後、fileTest が全件成功し (Windows だけのテスト 3 件を含む)、実行ユーザーに変更 (M) の権利しかないディレクトリでも引き継げることを確かめました。`.warn` は空です。CI 49277157358 (修正の前の版) の結果と、修正を含む次の CI を待ちます |
| 2026-12-15 01:31 | 4.2c の CI (権限の引き継ぎの修正の前の版) | CI 49277157358 は全ジョブが成功しました。docs-warns に、Doxygen の参照名の誤り (`CPLAT_ERR_NOT_SUPPORTED`、正しくは `CPLAT_ERR_UNSUPPORTED`) が 2 件あったため直しました (app/cplat 5562193c)。権限の引き継ぎの修正と合わせて CI を起動します |
| 2026-12-15 01:41 | 版 27 の質問 | 4.2a の CLI の着手前に、最終仕様がコマンド名、操作と対象の指定の書き方、値の書き方、置き換える前の検査を定めていないことが分かり、版 27 の質問 (Q-135 から Q-138) にしました。回答までの間は、4.2c の CI を待ち、4.2a のうち書き方によらない部分 (JSONC の値の位置の特定と置き換え) を調べます |
| 2026-12-15 05:14 | 版 27 の回答の検証と第 1 ゲートの通過 | Q-135 から Q-138 はすべて A で、補足はありませんでした (2026-12-15 05:12:21 JST 保存)。Q-111、Q-114、Q-115、Q-129、Q-130、Q-134 と矛盾しないことを確かめて解決済みとし、LADR-005 に加えました。未解決の Q と観点がないため第 1 ゲートを通過とし、版 28 を合意版にしました。最終仕様の「専用ファイルを変更する CLI」の節を改め、改訂部分の承認を依頼します |
| 2026-12-15 05:15 | 4.2c の完了 | 権限の引き継ぎの修正と参照名の修正を含む CI 49335773536 で、Linux (ol8、ol9、ol10)、Windows、docs のジョブが成功し、注釈と警告のアーティファクトはありませんでした。4.2c を完了にしました。4.2a は最終仕様の改訂部分の承認の後に着手します |
| 2026-12-15 05:17 | 第 2 ゲートの再承認 (版 28) と 4.2a の着手 | 「専用ファイルを変更する CLI」の節の改訂部分の承認を受けました。4.2a の CLI `porter-trace-config` に着手します |
| 2026-12-15 05:18 | 4.2a の停止と版 29 の質問 | CLI の実装に着手したところ、porter は共有ライブラリで、コマンドは公開 API だけを使えるため、専用ファイルのパスの導出と、一時ファイルの検査ができないことが分かりました。4.2a を止め、手段を版 29 の質問 (Q-139) にしました |
| 2026-12-15 05:25 | 版 29 の回答の検証と第 1 ゲートの通過 | Q-139 は A で、補足はありませんでした (2026-12-15 05:24:37 JST 保存)。解決済みとし、LADR-005 に加えました。第 1 ゲートを通過とし、版 30 を合意版にしました。最終仕様に公開 API と成果物の行を加え、改訂部分の承認を依頼します |
| 2026-12-15 05:34 | 第 2 ゲートの再承認 (版 30) と 4.2a の再開 | porter の公開 API を加えた部分の承認を受けました。4.2a の公開 API と CLI `porter-trace-config` に着手します |
| 2026-12-15 05:36 | 4.2a の委譲 | porter の公開 API (`potr_trace_config_path_derive()`、`potr_trace_config_path_free()`、`potr_trace_config_validate_file()`) と CLI `porter-trace-config` の実装、単体テスト、機能仕様、`docs/api.md`、`docs/config.md` を kiro-cli (opus) に依頼しました。終了コードは porter-config-check に合わせ、0 (成功)、1 (実行の失敗)、2 (設定の誤り) としました |
| 2026-12-15 06:30 | 4.2a の CLI と公開 API の実装と Linux の検証 | 委譲先 (kiro-cli) の CLI は cJSON で解析して書き戻すためコメントを失い、所有者と権限の引き継ぎと公開 API の検査も使っていませんでした。書き込みのテストも省いていたため、CLI を JSONC の字句の位置で値だけを置き換える形に書き直し、テストを作り直しました (CLI 12 件、公開 API 3 件)。公開 API の失敗時の出力の不備も直し、`docs/config.md` の CLI の節を最終仕様に合わせて書き直しました。Linux の局所テスト (exportTest、potrConfigValidateFileTest、configTraceTest、porter-config-checkTest を含む) は成功し、内容のある `.warn` はありません。porter 4b94bea で push し、Windows 側のセッションでの確認に進みます |
| 2026-12-15 12:27 | 4.2a の公開 API と CLI の完了 | CI 49409019718 は全ジョブが成功しました。docs-warns に、追加した `porter_spec.h` の Doxygen の警告 2 件 (`</tt>` の対応) があり、表現を直しました (porter de49ebf。手元の Doxygen で警告が消えることを確認し、CI での確認は次の CI に含めます)。Windows 側のセッションでも C4090 が消え、テストが成功しました。4.2a の公開 API と CLI の部分を完了とし、残りの定期確認は 4.3 と合わせて行います |
| 2026-12-16 00:58 | 4.3 の着手 | cplat の空白区切り行解析の案件の移行 (porter の porter-test、config_decode.c、tcpServer を含む) が終わったため、4.3 (記録の保持とファイル出力) と 4.2a の残り (専用ファイルの定期確認) を Fable に委譲しました |
| 2026-12-16 02:22 | 4.3 の実装の受領と版 31 の質問 | 委譲先から、記録の保持、ファイル出力、専用ファイルの定期確認の実装を受け取りました。Linux の単体テスト 8 ディレクトリが成功し、検査も 0 件でした (porter 94171d5)。最終仕様から一意に決まらない 4 点を仮の形で実装していたため、4.3 を止め、版 31 の質問 (Q-140 から Q-143) にしました。記録ヘッダーの配置は 4.6 で確定します |
| 2026-12-16 08:00 | 版 31 の回答の検証と最終仕様の改訂 | Q-140 から Q-143 はすべて A で、補足はありませんでした (2026-12-16 07:59:59 JST 保存)。解決済みとし、LADR-007 に加えました。第 1 ゲートを通過とし、版 32 を合意版にしました。4.3 の実装と一致するため、コードは変えません。最終仕様の「ファイルの保護と世代管理」に 4 点を加え、改訂部分の承認を依頼します。Windows での確認を Windows 側のセッションに依頼します |
| 2026-12-16 08:14 | 版 32 の改訂部分の承認 | ユーザーが「porter 4.3 の最終仕様の改訂部分 を承認します。」と回答し、記録ファイルの管理の 4 点を加えた最終仕様の改訂部分が承認されました。4.3 は Windows での確認 (CI 49665609908) を待ちます |
| 2026-12-16 08:14 | 4.5 と 4.4 の着手 | 4.3 の Windows での確認 (CI) を待つ間に、`potr_service_open()` の 6 引数化 (4.5) と送受信の記録点の組み込み (4.4) を、4.3 と同じ Fable に委譲しました。相手への抑制要求 (4.2b) は含めません |
| 2026-12-16 10:00 | 4.4 と 4.5 の実装の受領と版 33 の質問 | 委譲先 (Fable) から、記録点の組み込みと `potr_service_open()` の 6 引数化を受け取りました。Linux の単体テスト 51 ディレクトリと結合テスト 4 ディレクトリが成功し、新規テスト 24 件も成功しました。差分を確認し、最終仕様から一意に決まらない 1 点 (通信記録の準備で資源を確保できない場合) を版 33 の質問 (Q-144) にしました。実装は仮の形 (推奨の A) のままコミットし、Windows での確認は CI で行います |
| 2026-12-16 10:46 | 版 33 の回答の検証と最終仕様の改訂 | Q-144 は A で、補足はありませんでした (2026-12-16 10:45:30 JST 保存)。解決済みとし、LADR-014 に加えました。第 1 ゲートを通過とし、版 34 を合意版にしました。4.4 と 4.5 の実装と一致するため、コードは変えません。最終仕様の「サービスを開く」場合の記載に 1 段落を加え、改訂部分の承認を依頼します |
| 2026-12-16 10:53 | 版 34 の改訂部分の承認 | ユーザーが「2 つの最終仕様の改訂部分を承認します。」と回答し、資源を確保できない場合の段落を加えた最終仕様の改訂部分が承認されました。4.4 と 4.5 は Windows での確認 (CI 49689065166) を待ちます |
| 2026-12-16 12:28 | Windows でのビルドの失敗と修正 | CI 49665609908 (4.3 の確認) の Windows で、traceRecorderTest.cc の `std::unique_lock<std::mutex> lock(mutex);` が MSVC の C2660 (wait の引数の数) になりました。ロックのメンバー名を state_mutex に改め、波かっこで初期化する形に直しました (porter のテストだけの変更)。Linux の traceRecorderTest は成功。同じ誤りを含む CI 49689065166 を取り消し、修正を含む CI 49710175544 で 4.3、4.4、4.5 を確かめます |
| 2026-12-16 16:47 | Windows でのテストの失敗と修正 | CI 49710175544 の Windows で、porter のテストの 3 件が失敗しました (ほかの app と cplat は成功)。traceFileTest の 2 件は、期待するパスを `std::filesystem::path` で組み立てたため区切り文字が `\` になり、実装 (`cplat_path_join()`、区切り文字 `/`) と一致しなかったものです。traceMonitorTest の 1 件は、書き換えの前後でファイルの大きさが同じで、Windows では書き換えの時刻も同じになり、変更を検出できなかったものです。どちらもテストを直しました。あわせて、Doxygen の警告 (`trace_point.h` の `@ref` の直後の句点) を直しました。Linux での確認の後にコミットし、CI で確かめます |
| 2026-12-17 02:19 | 4.2a、4.3 から 4.5 の完了 | テストの修正を含む CI 49798069966 (root 65ae7aae) が、Windows を含めてすべて成功しました。注釈は GitHub Pages の大きさの警告 (既知) だけで、警告のまとめのアーティファクトはありません |
| 2026-12-24 14:14 | 残りの作業の計画と検討用 Markdown の版 35 | 再編成の後のソースと最終仕様の違いを調べ、残りの作業の計画を作った。4.2b (理由の 1 バイト、破棄する組み合わせなど) は、版の番号を除いて未実装だった。版 6 は、まだリリースしていないため、版 6 のまま入れる。4.2b が `main` に入るまで、porter をリリースしない。実装を S1 から S5 に分け、付属の道具、性能の測定、最終仕様の改訂を続ける。最終仕様から決まらない 5 点を、Q-145 から Q-149 で確認する。回答に依存しない S1 の一部と S2 の実装を始めた |
| 2026-12-24 19:08 | Q-145 から Q-149 の回答の確認と検討用 Markdown の版 36 | Q-145 は C、Q-146 は C (その他)、Q-147 から Q-149 は A。`tshark` を使うテストは、CI と `make bin-test` の対象にせず、必要なときに手元で実行する。LADR-009 と LADR-010 を改め、LADR-017 を加えた。最終仕様に、回答と、再編成の後の実装に合わせた訂正と、計画で決めた細目を反映した。改訂部分の承認を求める。Q-148 により、送信の速さの制限と、Windows の長いパスの porter の分を、この案件の完了を待たずに進める |
| 2026-12-24 19:16 | 4.2b の理由の 1 バイトと送信側の規則 | 設定の検査での専用ファイルの開き方と、文書の単位などの食い違いを直した (6ae3642)。フロー制御パケットの抑制の要求と解除に理由の 1 バイトを加え、通信記録だけの要求では、送出を止めても、相手の切断と除外の根拠にしないようにした (ea97508)。受信側が載せる理由は、まだ容量だけである。Linux の 28 ディレクトリの 1,383 件が成功し、内容のある `.warn` はない。製品の差分は自分で読み、容量だけの場合の判定が変わらないことを確かめた。処理を外す確認は、23 通りのうち 22 通りでテストが失敗することを担当が確かめ、残る 1 通りは実行中である。Windows は次の CI で確かめる。活動中の受信者の数え方は変えていない (有効な要求がある受信者を、理由によらず数える) |
| 2026-12-24 19:19 | 版 36 の改訂部分の承認と残りの実装の依頼 | ユーザーが「[通信記録] 最終仕様の改訂部分の承認をします。」と回答し、最終仕様の改訂部分が承認された。受信側の規則、自分の送出の抑制、結合テスト、形式の仕様と解析の道具、性能の測定の準備を、Opus 5.6 xhigh に依頼した |
| 2026-12-24 21:18 | 受け取らなかった入力の記録の値の修正と検討用 Markdown の版 37 | Q-149 の 3 つの分岐を直した (979f44a)。拒否している相手の DATA と PING は 22、採用していないセッションのフロー制御は 21、形式が不正なフロー制御は 16 で記録する。12 ディレクトリの 561 件が成功し、判定を外す 5 通りの確認で、対応する試験がすべて失敗した。S2 の確認で残っていた 1 通りも、試験が失敗することを担当が確かめた。同じ種類の分岐と、終了の理由の 2 点が、最終仕様から決まらないため、Q-150 と Q-151 で確認する。`261220-porter-session-state-reset` の残課題 BL-001 と BL-002 は対応済みになった |
| 2026-12-24 22:57 | 専用ファイルのパスの長さの上限の修正 | 最終仕様の「OS が扱えない長さ」に合わせ、上限を `PLATFORM_LONG_PATH_UTF8_SIZE` にした (ba16359)。Windows では 260 文字だった上限が、長いパスの上限になる。Linux では値が同じで、動作は変わらない。4 ディレクトリの 142 件が、受信側の処理などの次の段階の変更と合わせた状態で成功した。この修正だけの状態では動かしていない。Windows では、CI と、検証機での 260 文字を超える場所の専用ファイルの確認が残る |
| 2026-12-25 00:07 | 受信側の要求と、自分の送出の抑制 | 記録の使用率が高い間、受信側は理由付きの抑制を相手へ要求し、送信側は自分の新しい DATA の送出と送信要求の受付を止める (3ebb690)。相手への要求と解除は受信スレッドだけが送り、トレースのスレッドからは送らない。記録で止まっている間も、1 対 N の受信者の判定を毎回行う。送出上限を使わない `multicast` と `broadcast` の受信者だけは、記録の間だけ要求用の資源を持つ。Linux の 17 ディレクトリの 1,005 件が成功し、内容のある `.warn` はない。処理を外す 30 通りの確認では、すべてで対応するテストが通らなくなった (担当の報告)。製品の差分は自分で読み、最終仕様のとおりであることを確かめた。Windows は次の CI で確かめる |
| 2026-12-25 00:42 | 結合テストと残っていた記録のテスト | 抑制と停滞の結合テスト `porterTraceSuppressTest` (27 件) と、260 文字を超える場所の専用ファイル、送信の途中の失敗、平文を残さないことなどのテストを加えた (b046547)。製品は変えていない。13 ディレクトリの 693 件が成功し、内容のある `.warn` はない。トレースのスレッドから解除を送る版を複製で作ると、スレッドが重ならないことの確認が 6 つの構成のすべてで失敗し、検出できることを担当が確かめた。Windows は CI と cmk-lab3 で確かめる |
| 2026-12-25 00:48 | 記録を読む道具、記録の形式の文書、測定の引数 | 記録の表示、集計、メッセージの組み立てを行う `porter_trace.py`、Wireshark の解析器 `porter_trace.lua`、記録の形式の正本 `docs/trace-file-format.md` を加えた (fad19bc)。`porter-bench` に `--trace-file` を、`porter_bench_ab.py` に版ごとの引数と `trace` の行列を加えた (5ed6a9b、文書は 1fd30e1)。`bin_test` の 137 件が成功することを自分でも確かめた。担当の確認では、`tshark` 4.4.2 と Python の道具の表示が 17 ファイルで一致した。未確認: Windows と Linux の記録の一致 (`POTR-TRACE-COMP-003`)、Windows での動作、Wireshark の画面での表示、性能の測定 |
| 2026-12-25 03:37 | cmk-lab3 での確認と、見つかった不具合 | porter 8790578 と cplat a16d4ae3 で確かめた。15 ディレクトリの 785 件のうち 784 件が成功した。338 文字の場所にある専用ファイルでの記録と、`porter-trace-config` による停止、再開、20 回の連続した置き換えは、20 項目すべてが合格した。Windows で作った記録は、Linux の記録と、時刻などを除いて一致した (`POTR-TRACE-COMP-003`)。サンプルをリポジトリに加え (90ab622)、`tshark` と Python の道具の表示の一致も確かめた。サンプルの作成で一時ファイルが 1 個残る点を直した (8dcf672)。失敗した 1 件は、専用ファイルの検査と置き換えが重なるテスト (`config_is_replaced_while_being_validated`) で、10 回の置き換えのうち 1、2 回が失敗し、再試行も起きた。原因は cplat の `cplat_rename()` で、使っている `MoveFileExW` は、置き換え先が開かれていると、削除の共有があっても失敗する。最終仕様の「置き換えを妨げない開き方」を満たすため、`cplat_rename()` を、開かれているファイルも置き換えられる方法に直す (cplat の先行実装の承認の範囲) |
| 2026-12-25 04:37 | 抑制の Windows での確認 | CI 51611405989 (ルート 3fe492a9、porter 798b2f8、cplat a16d4ae3) が成功した。porter は Linux 3 種で各 2,332 件、Windows で 2,190 件、cplat は Linux で各 3,233 件、Windows で 3,195 件で、失敗は 0 件。警告のまとめはなく、注釈は既知の 1 件 (文書の発行物の大きさ) だけだった。理由付きの要求、受信側の要求、自分の送出の抑制が、Windows のテストでも成功した |
| 2026-12-25 04:57 | 専用ファイルの置き換えの失敗の修正 | cplat の `cplat_rename()` を、開いている側が削除の共有を許していれば、開かれているファイルも置き換えられる方法に直した (cplat d653cfd4、testfw 7f1ada9)。FAT32、exFAT、一部のネットワーク共有は OS が対応していないため、従来の方法で行い、開かれている間の置き換えは失敗する。あわせて、NTFS では、ディレクトリの改名の結果が Linux と同じになった (空のディレクトリは置き換え、既存のファイルへの改名は失敗)。失敗していた `config_is_replaced_while_being_validated` は cmk-lab3 で 20 回続けて成功し、再試行も起きなかった。`stdioTest` は Linux の 76 件と cmk-lab3 の 90 件、`porterSendRecvTest` は 85 件が成功した。担当が、処理を外す 23 通りの確認のすべてで、テストが失敗することを確かめた。CI (51656942890) で、両 OS の全体を確かめる |
| 2026-12-25 06:56 | Q-150 と Q-151 の回答の確認と検討用 Markdown の版 38 | どちらも A で、補足はなかった (2026-12-25 06:55:23 JST 保存)。Q-149 と、停滞の扱いの決定 (LADR-006) と矛盾しないことを確かめて解決済みとし、LADR-017 と LADR-006 に加えた。未回答の質問はない。最終仕様に、停滞の後の終了の理由と、記録の値の検証の 2 点を加え、改訂部分の承認を依頼する。承認までは、リポジトリの外の複製で実装を確かめる |
| 2026-12-25 07:00 | 版 38 の改訂部分の承認 | ユーザーが「[通信記録] 最終仕様の改訂部分を承認します。」と回答し、受け取らなかった入力の記録の値と、停滞の後の終了の理由の改訂が承認された。複製での実装と確認を続け、終わったら作業ツリーに反映する |
| 2026-12-25 07:45 | 結合テストと道具の Windows での確認 | CI 51637676914 (ルート 2abeb9e9、porter ee9923f) では、Linux の 3 種で porter の各 2,449 件が成功した。Windows の porter は、ログの集計で 1 件が失敗し、2 件が Windows では実行しない指定、ほかはすべて成功した。失敗は `config_is_replaced_while_being_validated` だけで、`cplat_rename()` の修正 (cplat d653cfd4) の前の版だったためである。警告のまとめはなく、注釈はこの失敗を示す 1 件だけだった。`porterTraceSuppressTest` は、Windows でも成功した。修正の後の版は、CI 51665401823 で確かめる |
| 2026-12-25 10:07 | 記録の値と終了の理由の修正と、検討用 Markdown の版 39 | Q-150 と Q-151 の回答のとおりに直した (5ac7fbe)。15 ディレクトリの 1,192 件が成功し、内容のある `.warn` はない。閉じるタイミングを固定したテストを 100 回、停滞の結合テストを 50 回繰り返し、終了の理由が変わらないことを担当が確かめた。処理を外す 17 通りの確認のすべてで、テストが失敗した。差分は自分で読んだ。停滞の後に、設定で無効にした場合と出力障害が起きた場合の理由は、これまでどおり、後の出来事になることがある。受信の記録の箇所をすべて調べ、同じ種類の分岐が残っていることが分かったため、Q-152 で確認する。Windows は CI で確かめる |
| 2026-12-25 11:05 | 性能の測定と受入条件の判定 | ほかの作業を止め、WSL (Linux) と cmk-lab3 (Windows) で続けて測った (porter 734af98、cplat e3d04994)。比べる相手は、最新の版から記録の処理だけを除いた版。事前確認の中央値の差は最大 0.49% (上限 1%) で、測り直しはなかった。結果は「反映と検証の記録」の表のとおりで、両 OS の 4 条件がすべて 97% 以上となり、合格した |
| 2026-12-25 11:17 | 専用ファイルの置き換えなどの Windows での確認 | CI 51665401823 (ルート 619a70d4、porter 988278d、cplat 4b6d63ad) が成功した。porter は Linux の 3 種で各 2,573 件、Windows で 2,430 件、cplat は Linux で各 3,249 件、Windows で 3,226 件で、失敗は 0 件。警告のまとめはなく、注釈は既知の 1 件 (文書の発行物の大きさ) だけだった。`cplat_rename()` の修正を含む版で、失敗していた `config_is_replaced_while_being_validated` が、Windows でも成功した。`5ac7fbe` の 2 点の修正は、この CI の版に含まれないため、次の CI で確かめる |
| 2026-12-25 12:22 | Wireshark の画面での表示の確認 | 使い捨てのコンテナーの中で Wireshark 4.6.4 の画面を動かし、`porter_trace.lua` を読み込んで、Windows で作ったサンプル (`windows-receiver.pcapng`) を開いた。8 件の記録の一覧、記録ヘッダーの項目と値、日本語の表示、3 個の DATA から組み立てた 3,000 バイトのメッセージのタブが出ることを、画面の画像で確かめた。ユーザーの確認は不要になった |
| 2026-12-25 14:01 | Q-152 の回答の確認と検討用 Markdown の版 40 | A で、補足はなかった (2026-12-25 14:00:23 JST 保存)。Q-149 と Q-150 の決定と矛盾しないことを確かめて解決済みとし、LADR-017 に加えた。未回答の質問はない。最終仕様の検証の表に、残りの分岐の行を加え、改訂部分の承認を依頼する。承認までは、リポジトリの外の複製で実装を確かめる |
| 2026-12-25 14:07 | 記録の値が決まらない分岐の発見と検討用 Markdown の版 41 | Q-152 の実装を複製で始めたところ、「捨てた理由ごとの値」とした鍵交換のパケットのうち、当てはめる値が最終仕様から決まらない分岐が 3 つ見つかった。コードを読んで状況を確かめ、Q-153 から Q-155 で確認する。版 40 の改訂部分の承認の依頼は取り下げ、回答を反映した後に改めて依頼する。複製での実装は、推奨の値で続け、回答に合わせて直す |
| 2026-12-25 14:14 | Q-153 から Q-155 の回答の確認と検討用 Markdown の版 42 | 3 件とも A で、補足はなかった (2026-12-25 14:13:30 JST 保存)。Q-149 と Q-152 の決定と矛盾しないことを確かめて解決済みとし、LADR-017 と最終仕様に加えた。未回答の質問はない。値が決まらない分岐がほかにないことを、鍵交換の処理を抜ける箇所の一覧で確かめてから、改訂部分の承認を依頼する |
| 2026-12-25 14:17 | 鍵交換と鍵のパケットを捨てる箇所の一覧の確認と検討用 Markdown の版 43 | 担当が、使わずに抜ける箇所と、応答だけに使う箇所をすべて書き出した。一覧をコードと照合した。値が決まらないとされた 5 つのうち、3 つ (グループ通信で始めない側) は Q-156 で確認する。拒否している相手から届いた鍵のパケットは、実際に捨てた判定が拒否であることから 22、開封の処理の中のメモリ不足は、開封の関数がメモリ不足を区別して返しており、最終仕様の「メモリ不足は資源を確保できない」に当たることから 24 とする。担当が変更なしとした、役割や通信種別で使わない鍵のパケットは、Q-152 の決定と値の説明が食い違うため、Q-157 で確認する |
| 2026-12-25 14:22 | メモリ不足を区別できない処理の確認と検討用 Markdown の版 44 | 開封のメモリ不足は、どの経路でも 24 にできた。鍵の計算、証明書による鍵交換、鍵の取り出しの 3 つの処理では、途中の関数がほかの失敗と同じ値にまとめており、区別できないことをコードで確かめた。最終仕様の例外になるため、Q-158 で確認する。TCP の接続を確立した後に届いた鍵のパケットは、Q-157 の「1 対 1 の通信など」に含まれるため、Q-157 の回答に合わせる |
| 2026-12-25 15:06 | Q-156 から Q-158 の回答の確認と検討用 Markdown の版 45 | 3 件とも A で、補足はなかった (2026-12-25 15:05:43 JST 保存)。これまでの決定と矛盾しないことを確かめて解決済みとし、LADR-017 に加えた。未回答の質問はない。最終仕様では、捨てた入力と値の対応を「記録の単位と識別情報」の独立した表にまとめ直した。鍵交換と鍵のパケットを捨てる箇所の一覧は、すべてこの表に当たる。改訂部分の承認を依頼する |
| 2026-12-25 15:08 | 最終仕様の改訂部分の承認 | 前提合意版 45 の改訂部分 (「捨てた入力と記録の値」の表と、検証の表の行) を、対話で承認した。質問にせず決めた 2 つの値 (拒否している相手から届いた鍵のパケットは 22、開封の途中でのメモリ不足は 24) も、依頼の中で示した。複製で進めている実装とテストを確かめた後、作業ツリーへ反映する |
| 2026-12-25 15:12 | 実装と「捨てた入力と記録の値」の表の照合 | 担当の照合で、表と違う箇所が 5 つ見つかり、承認済みの最終仕様から扱いを決めた。TCP で鍵の確立の途中に届いた鍵のパケットと、証明書方式でないサービスに届いた鍵のパケットは、鍵のパケットを使わない側に当たるため 16 に直す。TCP で最初のパケットを読んだ後に、時計や資源の失敗で接続を閉じた場合は、記録が残らないため、24 で 1 件残すように直す。送出上限を使わない受信者が受けた監視対象の一覧は、役割としては受け取るパケットであり、PING の処理中の時計の失敗は、受信検証が成功した後であるため、どちらも受け取った記録 (0) のままとする |
| 2026-12-25 16:15 | Q-150 と Q-151 の修正の Windows での確認 | CI 51708242092 (ルート 146f8bc8、porter 6891948、cplat e3d0499、doxyfw bfe2d57) が成功した。porter は Linux の 3 種で各 2,583 件、Windows で 2,440 件、cplat は Linux で各 3,249 件、Windows で 3,226 件で、失敗は 0 件。警告のまとめはなく、注釈は既知の 1 件 (文書の発行物の大きさ) だけだった。`5ac7fbe` の 2 点の修正 (受け取らなかった入力の記録の値、停滞の後の終了の理由) を、両 OS で確かめた |
| 2026-12-25 17:15 | 記録の値の修正の受け取りと検討用 Markdown の版 46 | 担当から差分を受け取り、製品側をすべて自分で読んだ。変わるのは記録の値だけで、通信の動作が変わらないことを、RAW の片方向の送信者の打ち切りと、TCP の先読みの長さを 0 にする時点についても、前後のコードで確かめた。担当の確認では、影響する 16 ディレクトリの 1,130 件が成功し、判定を外す 78 通りのすべてでテストが失敗した。作業ツリーへ反映し、中心になるテストを動かしている。受信を止める途中で処理しなかったフレームの扱いが決まっていないため、Q-159 で確認する |
| 2026-12-25 17:48 | 記録の値の修正のコミットと、Q-159 の回答の確認、検討用 Markdown の版 47 | Q-152 から Q-158 の決定のとおりの修正をコミットした (f5c5edc)。作業ツリーで、中心になる 4 つのディレクトリの 236 件が成功し、内容のある `.warn` はない。Q-159 は A で、補足はなかった (2026-12-25 17:25:42 JST 保存)。LADR-017 と最終仕様に加えた。未回答の質問はない。改訂部分の承認を依頼し、承認の後に `docs/trace-file-format.md` へ書く。Windows は次の CI で確かめる |
| 2026-12-25 20:19 | 残課題の整理 | 残課題一覧を整理した。残りは BL-001 (保存先のディスクの空き容量の監視) の 1 件。構成の検査が Windows で専用ファイルの置き換えを妨げるおそれ (旧 BL-002) は解消したため、一覧から除いた。専用ファイルは置き換えを妨げない開き方で読むように直しており (6ae3642)、検査の途中で置き換えるテスト `config_is_replaced_while_being_validated` が、Windows の CI 51725452267 で成功した |
| 2026-12-25 22:31 | 送信側の抑制のテストの、Windows での失敗と修正 | 別のセッションのプル リクエストの CI 51754465243 の Windows で、`porterTraceSuppressSenderTest.delayed_trace_of_sender_stops_own_data` の `multicast` と `tcp_bidir` が失敗した。テストの送る側は、相手に届いていない件数が 128 に達すると、送信 API を呼ばずに待つ。最後に送ったパケットが抑制の開始より先に届くと、上限まで受け付けた状態で抑制が始まり、API を呼ばないため、`POTR_ERR_FULL` を数えられなかった。送信の直後に 3 ミリ秒待たせてこの順序を作ると、元のテストは `tcp_bidir` で 5 回とも失敗し、直した版は 20 回すべて成功した。製品の動作は正しい。受信が止まった後に先行の上限を 1 回分だけ広げ、必ず API を呼ぶように直した。テスト ディレクトリの 28 件が成功した。Windows は、次の CI で確かめる |
| 2026-12-26 00:14 | 最終仕様の改訂部分の承認と反映 | 前提合意版 47 の改訂部分 (TCP で受信を止める途中に、処理しなかったフレームは記録しない) を、対話で承認した。`docs/trace-file-format.md` に、記録しない場合として書いた (d9fde83)。製品の動作は、もともと記録しない形のため変えていない |
| 2026-12-26 00:31 | 受入条件の判定と簡易 ADR の最終確認 | 担当が受入条件を照合し、「版の相互接続」を除くすべてを満たした。最後に両 OS の間で確かめたのは 2026-12-22 の版で、その後にパケットの形式が変わったため、いまの版で確かめ直す。物理ホストで通信を待ち受けるため、ユーザーの確認を受けてから行う。簡易 ADR に、最終仕様と実装より古い記載が 8 か所あったため、最終仕様に合わせた。最終仕様は、実装と正本文書に合わせて 3 か所の文言を補った (16 は UDP の片方向の送信者、24 に TCP の接続の登録とスレッドの開始の失敗、置き換えの再試行は両 OS)。動作は変わらない。自動のテストで足りない 4 点は、テストを加える |
| 2026-12-26 00:34 | 版の相互接続の確認の環境の変更 | 物理ホストは使わず、Linux の検証機 (cmk-lab1) と Windows の検証機 (cmk-lab3) の間で、`interop_matrix.py` と同じ組み合わせ (`basic` の 24 件と `flow-control` の 8 件) を確かめることにした。このため、ユーザーの確認は要らなくなった。別の担当が、いまの版で両側をビルドして実行する |
| 2026-12-26 01:06 | 版の相互接続の確認 | cmk-lab1 (Oracle Linux 9) と cmk-lab3 (Windows 11) を、porter e4e0f30、cplat 3f161aa1、OpenSSL 3.5.10 の同じソースからビルドし、`interop_matrix.py` の Linux 側の起動だけを SSH に差し替えて実行した。`basic` の 24 件と `flow-control` の 8 件が、両方の向きですべて成功した。同じ通信を両側で記録し、送った記録と受けた記録が、すべてのパケットで一致した。通信記録を理由とする抑制の要求も、両方の向きで起こし、要求の後に DATA が止まり、解除の後に再開することを確かめた。これで受入条件をすべて満たした。検証機は元に戻し、新しく残したものはない |
| 2026-12-26 01:35 | テストの追加と、構成の検査の 2 点、検討用 Markdown の版 48 | 自動のテストがなかった 4 点 (時刻の範囲、REPORT と FLOW_CONTROL の平文、サービス ID と送信元の違い、項目ごとの型の誤り) のテストを加えた (b43cfaa)。5 ディレクトリの 330 件が成功し、判定を外す 26 通りのすべてでテストが失敗した。結合テストの 2 件は、負荷の有無を合わせて 200 回成功した。`porter-config-check` に 2 点の問題が見つかった。専用ファイルを読めない場合に `OK` と終了コード 0 になる件は、`docs/config.md` の終了コードの表 (ファイルを開けない、読み取りの失敗は 1) に合わせて直す。専用ファイルの誤りをサービス設定の名前で表示する件は、文書から決まらないため、Q-160 で確認する |
| 2026-12-26 01:45 | 受け取らなかった入力の記録の値の、両 OS での確認 | CI 51763304129 (ルート 36c4dec2、porter 3a4d56f、cplat 3f161aa1、doxyfw 441b1b4、OpenSSL 3.5.10) が成功した。porter は Linux の 3 種で各 2,638 件、Windows で 2,495 件、cplat は Linux で各 3,249 件、Windows で 3,226 件で、失敗は 0 件。警告のまとめはない。Oracle Linux 8 の porter のジョブは、1 回目に実行環境との通信が切れて中断したため、再実行した。Q-152 から Q-158 の修正を、両 OS で確かめた |
| 2026-12-26 03:26 | 専用ファイルを読めない場合の構成の検査の修正と、送信側の抑制のテストの Windows での確認 | 専用ファイルがあるのに読めない場合に、`potr_config_validate_file()` が `POTR_ERR_IO` を返し、`porter-config-check` が、読めなかったファイルの名前を出して終了コード 1 で終わるように直した (e901adf)。読めたファイルの誤りの報告は残る。サービスを開く処理は、この関数を使わないため変わらない。3 ディレクトリの 25 件が成功し、判定を外す 10 通りのすべてでテストが失敗した。設定ファイル名が長く、専用ファイル名が OS の上限を超える場合も、読めない場合として終了コード 1 になる。25e789f の送信側の抑制のテストは、CI 51792821998 の Windows で成功した |
| 2026-12-26 05:03 | Q-160 の回答の確認と検討用 Markdown の版 49 | 対話で A の回答を受けた。補足はなかった。LADR-018 を加え、最終仕様の「専用ファイルの読み込みと監視」に、構成の検査での表示と、読めない場合の扱いを加えた。未回答の質問はない。改訂部分の承認を依頼する。実装とテストは、複製で終わっている |
| 2026-12-26 08:10 | 最終仕様の改訂部分の承認と、誤りの表示の修正の反映 | 前提合意版 49 の改訂部分 (構成の検査での、誤りの表示と、読めない場合の扱い) を、対話で承認した。`potr_config_issue` に、誤りがあるファイルのパスを加え、`porter-config-check` の誤りの行を、そのファイルの名前で始めるようにした (8545fd4)。6 ディレクトリの 91 件が成功し、内容のある `.warn` はない。Windows は、次の CI で確かめる |
| 2026-12-26 08:43 | 追加したテストと、専用ファイルを読めない場合の修正の、両 OS での確認 | CI 51829058256 (ルート bb06313c、porter 2bda01e、doxyfw a5cddf5) が、すべてのジョブで成功した。porter は Linux の 3 種で各 2,664 件、Windows で 2,521 件、cplat は Linux で各 3,249 件、Windows で 3,226 件で、失敗は 0 件。警告のまとめはなく、注釈は既知の 1 件 (文書の発行物の大きさ) だけだった。受入条件の確認で加えたテストと、e901adf の修正を、両 OS で確かめた。8545fd4 の表示の修正は、CI 51862333940 で確かめる |
| 2026-12-26 12:22 | 誤りがあるファイルの名前の表示の、両 OS での確認と、作業の完了 | CI 51862333940 (ルート ff6a5281、porter 8545fd4) が、25 件のジョブのすべてで成功した。porter は Linux の 3 種で各 2,665 件、Windows で 2,522 件、cplat は Linux で各 3,249 件、Windows で 3,226 件で、失敗は 0 件。警告のまとめはなく、注釈は既知の 1 件 (文書の公開物の大きさ) だけだった。作業 WBS の 4.7 と 4.9 を完了とした。残りは、成果物の承認 |

## 反映と検証の記録

前提合意版 9 と最終仕様の受入条件を照合しました。全 62 件の選択、評価、決定事項との対応、4 文書のリンクと Markdown の整形を確認しました。実装と動作検証は未着手です。

4.2 と 4.2d の Linux の局所検証 (2026-12-14 09:18): cplat の pathNameTest と exportTest、porter の configTraceTest (41 件)、potrConfigValidateFileTest、configFileLoadTest、porter-config-checkTest が成功し、`.warn` は空です。Windows でも同じテストが成功しました (2026-12-14 Windows 側のセッションの報告)。

4.2a の公開 API と CLI の検証 (2026-12-15 12:27): Linux で porter-trace-configTest (12 件)、potrTraceConfigApiTest (3 件)、configTraceTest (41 件)、exportTest が成功しました。Windows 側のセッションで porter-trace-configTest (11 件)、potrTraceConfigApiTest (3 件)、configTraceTest (41 件) が成功し、内容のある `.warn` はありません。CI 49409019718 は全ジョブが成功し、注釈は警告のまとめの 1 件で、docs-warns の Doxygen の警告 2 件は porter de49ebf で直しました。

### 記録の保持とファイル出力、定期確認の実装 (WBS 4.3 と 4.2a、2026-12-16 02:22)

記録点 (4.4) に先立ち、記録を保持してファイルへ出力する部品を、`prod/libsrc/porter/trace/` に独立して作りました。まだサービスの開閉と送受信からは呼ばれません。

| 部品 | 役割 |
| --- | --- |
| `trace_format` | pcapng のブロックの組み立て (`LINKTYPE_USER0`、版付きの記録ヘッダー) |
| `trace_buffer` | 未出力の記録の保持、80% と 50% の抑制の判定、1 秒の停滞の検出 |
| `trace_file` | 記録ファイルの作成 (新規作成のみ、所有者だけ)、世代の切り替えと削除 |
| `trace_monitor` | 専用ファイルの読み込み、1 秒ごとの変更の検出、5 秒の猶予 |
| `trace_recorder` | トレースのスレッド、記録の受付、close の 1 秒と 2 秒の手順、切り離し |

既存の変更: `potr_internal_config_document_parse()` を load から切り出し、`potr_internal_trace_config_decode_service()` を加えました。

Linux の単体テスト: traceFormatTest 4 件、traceBufferTest 18 件、traceFileTest 10 件、traceMonitorTest 12 件、traceRecorderTest 21 件、configTraceTest 48 件、configDocumentTest 5 件、exportTest 2 件がすべて成功しました。内容のある `.warn` はなく、3 種の検査は 0 件、機能仕様の検証は成功です。

仮の形で実装した点:

- Q-140 から Q-143 の 4 点。回答が推奨と異なる場合は直します。
- 記録ヘッダーの配置 (パケット 104 バイト、集計 64 バイト) と集計の理由の値。形式の仕様は 4.6 で確定し、異なれば `trace_format` を直します。

最終仕様から導いた細部:

- 使用量には、記録ごとの管理情報 8 バイトを含めます。メモリの上限に対する実際の使用量であるためです。
- ライブラリの参照は、切り離すときだけ、参照を保持する見届け役のスレッドを作って保持します。「切り離した場合だけ保持」に合わせるためです。
- 停滞や出力障害で止まった記録は、専用ファイルが次に変わるまで再開しません。
- 欠落は、次の書き込みの直前に集計として書きます。

未確認の事項:

- Windows でのビルドとテスト (Q の回答の後にまとめて依頼します)。
- 記録ファイルの読み取り (4.6)。
- 記録点からの呼び出し順 (4.4、4.5)。

### 送受信の記録点と potr_service_open() の 6 引数化 (WBS 4.4 と 4.5、2026-12-16 10:00)

`potr_service_open()` に第 6 引数 `trace_config_path` を加え、指定したサービスで通信スレッドの起動前に recorder を作るようにしました。送信と受信の記録点を通信スレッドと close に組み込み、`potr_service_close()` は通信スレッドと通知スレッドの停止後に recorder を閉じます。

| 部品と箇所 | 内容 |
| --- | --- |
| `trace_point` | 記録点の関数と、recorder がないサービスで関数を呼ばないインラインのラッパー、受信の破棄の理由 (16 から 22 の暫定値。4.6 で確定)、TCP の相手の保持 |
| 送信の記録点 | ソケットへの送出の結果が分かった後。再送の印は NACK による再送と TCP の送り直しの呼び出し元から渡し、DATA だけに付ける |
| 受信の記録点 | 受信検証 (解析、サービス ID、送信元、認証と開封、リプレイ、セッションの採否) の結果が決まった時点。検証の通過後の重複の除去などは受け入れとして記録する |
| HANDSHAKE と KEY | `potr_internal_certificate_connect()` を 7 引数にして記録する。UDP の HANDSHAKE は受信の入口で受け入れとして記録する |
| `potr_service_open_from_config()` | 設定ファイルから専用ファイルのパスを導き、長すぎる場合は通信記録を使わず WARNING を 1 回残す |
| 呼び出し元の移行 | test の呼び出し元と porter-bench に第 6 引数 `NULL` を加えた。porter-bench の専用ファイルの引数は 4.10 で加える |

Linux の検証: 単体テストとコマンドのテスト 51 ディレクトリ、結合テスト 4 ディレクトリ (porterSendRecvTest 57 件、certificateTest 33 件、configFileLoadTest と porterCancelFailureTest の 8 件) が成功しました。新規テスト 24 件 (tracePointTest 9 件、potrServiceOpenFromConfigTest 4 件、potrServiceOpenTraceTest 5 件、potrServiceCloseTraceTest 3 件、porterSendRecvTraceTest 3 件) を含みます。内容のある `.warn` はなく、3 種の検査、`clang-format`、機能仕様の検証は指摘がありません。

仮の形で実装した点:

- 通信記録の準備で資源を確保できない場合は、開く処理を失敗させます (Q-144 で A に確定)。
- 受信の破棄の理由の値。形式の仕様 (4.6) で確定します。

テストで直接は確かめていない部分:

- UDP の一括送信の途中の失敗と、TCP の連結した書き込みの途中の失敗の記録 (FUNC-027 の一部)。
- 実際の再送の経路から再送の印が渡ること (FUNC-030 の一部)。記録点の側だけ確かめました。

未確認の事項:

- Windows でのビルドとテスト (MSVC の mock のリンク 8 個、`trace_point.h` のインライン関数と 64 ビットのアトミック、`PLATFORM_PATH_MAX` の境界のテスト、porterSendRecvTraceTest)。CI で確かめます。
- `potr_internal_trace_recorder_poll()` と送出の抑制の配線は 4.2b で行います。

Table: 性能の受入条件の判定 (記録の処理を除いた版に対する、スループットの中央値の割合。合格は 97% 以上)

| 条件 | Linux の UDP | Linux の TCP | Windows の UDP | Windows の TCP |
| --- | --- | --- | --- | --- |
| 専用ファイルのパスの指定なし | 100.1% | 99.4% | 100.2% | 99.2% |
| 記録を無効にした専用ファイルを監視 | 100.7% | 99.8% | 100.5% | 100.2% |

記録中の速さ (参考。合否の条件なし) は、パスの指定なしに対して 98.5% から 100.5% で、12 条件とも記録の欠落は 0 件でした。

Table: 記録中の保存件数 (欠落はすべて 0 件、欠落率 0%)

| 条件 | メタデータのみ | 先頭 64 バイト | 全文 |
| --- | --- | --- | --- |
| Linux の UDP | 661,860 | 662,436 | 661,498 |
| Linux の TCP | 653,140 | 650,414 | 653,832 |
| Windows の UDP | 573,330 | 573,110 | 571,496 |
| Windows の TCP | 549,408 | 545,356 | 543,196 |

受入条件の判定 (2026-12-26、porter ee948d8): 「通信記録の受入条件と検証方法」の 15 行と、最終仕様の「検証方法」の 13 行を、すべて満たします。「版の相互接続」は、Linux と Windows の検証機の間で、いまの版の 32 件 (`basic` の 24 件と `flow-control` の 8 件) がすべて成功したことで確かめました。根拠のテストは、機能仕様の要件との対応と、担当の照合で確かめました。自動のテストで足りなかった点 (時刻の範囲、REPORT と FLOW_CONTROL の平文、サービス ID と送信元の違いの記録、項目ごとの型の誤り、既定の 16 MiB での抑制、プロセスの終了) は、個別に動かして確かめました。Lua の解析器は、TShark 4.4.2 で 6 ファイル (記録 110 件) を比べ、不一致は 0 件でした。
