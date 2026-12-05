<!--
生成元: agree-before-implement スキル
文書種別: 検討用 Markdown (discussion)
最終更新日時: 2026-12-05 16:33:36 JST
最終更新エージェント: claude code (Opus 5.5) / セッション ID: session_01KJc53R2XfgT46ezF35ydEq
稼働 OS: Linux (WSL)
上流文書: `261205-porter-test-diagnostics-overview.md` (全体管理文書)。削除されている場合があります。
下流文書: `261205-porter-test-diagnostics-lightadr.md` (簡易 ADR)、`261205-porter-test-diagnostics-design.md` (最終仕様)、`261205-porter-test-diagnostics-backlog.md` (残課題一覧)。未作成の場合や、削除されている場合があります。
再開手順: このファイルを開いたエージェントは、作業の前に agree-before-implement スキルを読み込んでください。ユーザーが編集した最新版を読み直し、上流文書の全体管理文書が存在する場合は、その再開手順に従って作業 WBS の `← **CURRENT**` の項目から再開します。存在しない場合は、各 Q の **Status** から未回答と未解決の Q を特定し、扱いをユーザーに確認してください。この文書には Q&A の本文だけを置き、新しい Q は末尾へ追記します。作業 WBS、質問一覧、観点別の確認などの管理情報をこの文書へ追加しないでください。最終更新エージェントのセッション情報や稼働 OS・最終更新日時が参照可能であれば再開時のコンテキストや環境差分の把握に利用し、別エージェントや別環境・別 OS からの引き継ぎ、担当変更によりセッションが見つからない場合も異常とせず、文書の記載から継続してください。
-->

# 261205 porter テストの命名と診断 検討

ファイル名: `261205-porter-test-diagnostics-discussion.md`

## 明確化のための確認項目

### Q-001 命名を直す範囲

**Status**

解決済み

**Question**

テストのファイル名、スイート名、ディレクトリ名を lowerCamelCase に直す範囲を、どこまでにしますか。

**Context**

- **経緯と背景**: 対策元の BL-002 は、`app/porter/test/src/integration/porterSendRecvTest/tcp_allocation_failure_test.cc` (スイート名も `tcp_allocation_failure_test`) の 1 ファイルを対象にしています。2026-12-05 に Git 管理下のテストを調べたところ、同じ形の不適合がほかにもありました。
- **porter の不適合 (Git 管理下の 78 本の `.cc` のうち)**:

    | 場所 | 現状 | 規範に沿う名前の例 |
    | --- | --- | --- |
    | `test/src/integration/porterSendRecvTest/tcp_allocation_failure_test.cc` | ファイル名とスイート名が snake_case (ディレクトリ名は適合) | `tcpAllocationFailureTest.cc`、スイート `tcpAllocationFailureTest` |
    | `test/src/libporter/auth_test/auth_test.cc` | ディレクトリ名とファイル名が snake_case。1 ファイルに 4 スイート (`auth_test` 16 件、`auth_transport_test` 7 件、`auth_success_test` 1 件、`auth_rejection_test` 1 件)。対象は `prod/libsrc/porter/security/potr_auth.c` | ディレクトリ `potrAuthTest`、スイートごとに 1 ファイル |
    | `test/src/libporter/potr_peer_disconnect_test/potr_peer_disconnect_test.cc` | ディレクトリ名とファイル名が snake_case。スイート名は `potrDisconnectPeerTest` で、ファイル名と不一致 | ディレクトリとファイルとスイートを `potrPeerDisconnectTest` |
    | `test/src/libporter/potr_service_send_test/potr_service_send_test.cc` | ディレクトリ名とファイル名が snake_case。スイート名は `potrSendTest` で、ファイル名と不一致 | ディレクトリとファイルとスイートを `potrServiceSendTest` |

- `auth_test` のディレクトリ名は、テストの外からも参照されています。`auth_test/data/` の証明書を、`test/src/integration/certificateTest/certificate_test_support.h`、`bin/interop_matrix.py`、`bin_test/test_interop_matrix.py`、`docs/interop-test.md` が参照します。ディレクトリ名を変える場合は、これらも同時に直します。
- `tcp_allocation_failure_test.cc` の名前は、makefile、makepart、CI、正本文書のどこからも参照されていません (ディレクトリ内のすべての `.cc` がビルド対象のため)。変更は、ファイル名、クラス名、`TEST_P` と `INSTANTIATE_TEST_SUITE_P` の第 2 引数、サブ手順の名前 (`tcp_allocation_failure_test.SetUp` と `.TearDown`、参照 2 か所) で完結します。テスト エビデンスのスイート名は変わります。
- **ほかの app の不適合 (参考)**: cplat に、ディレクトリ名とファイル名に `_` が残るテストが 4 件あります (`trace_etwTest`、`trace_etw_sessionTest`、`trace_fileTest`、`trace_syslogTest`)。ルートの app にも、`override-sample` の `libbase_lifecycleTest`、`tutorial` の `param-test1.cc` などがあります。cplat のテストは、進行中の案件 261204-managed-system と同じサブモジュールにあります。
- **各案の違い**:
    - 案 A: porter の 4 か所をすべて直します。`auth_test` は、ディレクトリの改名、4 スイートのファイルの分割、外部の参照 4 か所の更新を伴う中規模の変更です。
    - 案 B: BL-002 の 1 ファイルだけを直します。porter の残りの 3 か所は、この案件の残課題一覧へ送ります。
    - 案 C: 案 A に加え、cplat とルートの app の不適合も直します。書き込み先が cplat とルートへ広がり、案件 261204-managed-system とコミットの順序の調整が要ります。

**Answer**

選択方式: 単一選択

- [ ] A: (推奨) porter の 4 か所 (`tcp_allocation_failure_test.cc`、`auth_test`、`potr_peer_disconnect_test`、`potr_service_send_test`) をすべて直す。
- [ ] B: BL-002 の `tcp_allocation_failure_test.cc` だけを直し、残りは残課題一覧へ送る。
- [x] C: porter に加え、cplat とルートの app の不適合も直す。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-05 09:05:30 JST

**Assessment**

選択は C です (推奨は A)。porter の 4 か所に加え、cplat の 4 件 (`trace_etwTest` など) とルートの app (`override-sample` の `libbase_lifecycleTest`、`tutorial` の `param-test1.cc` など) の不適合も直します。不適合の全件は、最終仕様の作成時に一覧で示します。cplat の変更は案件 261204-managed-system とサブモジュールが同じため、そのコミットの後に行います。ルートの app のテストは案件 261205-test-tag-placement の一括の変更と重なるため、コミットの順序を調整します。いずれも順序の調整で解決でき、回答の意図と矛盾しないため、解決済みとします。

**History**

- 2026-12-05 09:05: 回答 (C)。範囲の拡大に伴う順序の調整を記録。解決済み。

**Recommendation**

推奨: A  
優先した基準: porter の中での命名の統一を優先し、次に、並行する案件との書き込み先の重なりを避けることを優先しました。  
理由: 同じ app に同じ形の不適合を残すと、名前の規則を推測できない状態が続きます。案 C は命名の統一の範囲が最も広い一方で、cplat への書き込みが案件 261204-managed-system と重なります。[Q-002](#q-002-命名の規則の明記) で規則を正本に明記する場合、案 A と案 B では、ほかの app に規則と合わないテストが残る点に注意が要ります。その場合、残る不適合はこの案件の残課題一覧へ記録します。

**Related**

[Q-002](#q-002-命名の規則の明記)、[Q-007](#q-007-ハイフンを含むコマンドのテストの名前)、[Q-008](#q-008-先頭が大文字のスイート名)、[Q-009](#q-009-複数のスイートを持つファイルの分割)、[Q-010](#q-010-例示用のテストの名前)

### Q-002 命名の規則の明記

**Status**

解決済み

**Question**

テスト ファイル名とスイート名を lowerCamelCase で `Test` を付けた名前にする規則を、`framework/testfw/docs/how-to-test.md` に明記しますか。

**Context**

- **経緯と背景**: 対策元の BL-002 は、「テスト名の命名規則 (lowerCamelCase) を `how-to-test.md` に明記するかもあわせて判断します」としています。
- **現状の規範** (`framework/testfw/docs/how-to-test.md` の 88〜105 行目):
    - ディレクトリ名は、「対象ソースのファイル名を lowerCamelCase 化して `Test` を付けた名前とします」と明記されています。
    - テスト ファイル名とスイート名は、「一致させ、1 ファイルに 1 スイートのみを配置します」とだけ定めています。lowerCamelCase であることは、次の例から読み取れるだけです。

      ```text
      prod/libsrc/sample/sample_name.c
          -> test/src/libsampleTest/sampleNameTest/
             +- sampleFooTest.cc   TEST_F(sampleFooTest, ...)
             +- sampleBarTest.cc   TEST_F(sampleBarTest, ...)
      ```

- このため、`tcp_allocation_failure_test.cc` は、ファイル名とスイート名が一致しており、明記された規則には違反していません。規則を明記しないまま直すと、直す根拠が例だけになります。
- **各案の具体例**:
    - 案 A: 「テスト ファイルとスイート名を一致させる」の節に、次の趣旨の 1 文を加えます。

      ```text
      テスト ファイル名とスイート名は、lowerCamelCase で末尾に Test を付けた名前とします。
      ```

      testfw のサブモジュールの文書を変えます。
    - 案 B: 規範は変えず、porter のテストの名前だけを直します。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) `how-to-test.md` に規則を明記する。
- [ ] B: 明記せず、名前だけを直す。
- [ ] C: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-05 09:05:30 JST

**Assessment**

選択は A (推奨) です。Q-001 が C のため、規則を明記しても不適合のテストは残りません。未解決事項はなく、解決済みとします。

**History**

- 2026-12-05 09:05: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: 規範と実装の対応を明確にすることを優先しました。  
理由: 規則が例から読み取れるだけでは、同じ不適合が再び入ります。明記は 1 文で、testfw の動作には影響しません。[Q-001](#q-001-命名を直す範囲) で案 C 以外を選ぶと、明記した規則に合わないテストがほかの app に残るため、その一覧を残課題として記録する必要があります。

**Related**

[Q-001](#q-001-命名を直す範囲)、[Q-007](#q-007-ハイフンを含むコマンドのテストの名前)、[Q-008](#q-008-先頭が大文字のスイート名)、[Q-010](#q-010-例示用のテストの名前)

### Q-003 待ち受けの失敗の診断の範囲

**Status**

解決済み

**Question**

結合テストで、子プロセスの `porter-test` が待ち受けの開始に失敗したときの理由を示す対策を、どこまで行いますか。

**Context**

- **経緯と背景**: 対策元の BL-023 は、`porter-test` を子プロセスとして使う結合テストで、待ち受けの失敗の理由がテストの出力に出ないという課題です。2026-12-05 の作業ツリーで確かめた現状は次のとおりです。
- **テストの側** (`app/porter/test/src/integration/porterSendRecvTest/porterSendRecvTest.cc` の 358〜363 行目):

    ```cpp
    recv_h_ = startProcessAsync(recv_path, {"receiver", config_path, "10"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。
    ASSERT_TRUE(
        tryWaitForOutput(recv_h_, "受信待機中", 5000)); // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    ```

    待機が期限切れになると、`ASSERT_TRUE` の失敗だけが報告され、子プロセスの標準出力と標準エラーは表示されません。`porter-test` を使う結合テストのうち、`"受信待機中"` を待つ箇所は 23 か所あります。ログ レベル (`-l`) を指定している起動は、85 か所のうち 5 か所です。
- **コマンドの側** (`app/porter/prod/src/cmd/porter-test/porter-test.c` の 1944〜1949 行目と 1862〜1883 行目): サービスを開けなかった場合、ログ レベルによらず、標準エラーへ次の形のメッセージを出します。

    ```text
    エラー: サービス 10 を開けませんでした (POTR_ERR_...)。
    ```

    ここに出るのは porter のエラーの名前だけです。ポートが使用中であるなどの OS のエラーは、トレースにだけ出るため、`-l ERROR` 以上を指定しないと表示されません。
- つまり、不足は 2 つあります。テストが子プロセスの出力を失敗時に示さないことと、コマンドの既定の出力に OS のエラーが含まれないことです。
- **各案の違い**:
    - 案 A: テストだけを変えます。子プロセスの起動に `-l ERROR` を加え、待機が失敗したときに、子プロセスの標準出力と標準エラーをテストの失敗のメッセージへ出します。コマンドの出力の契約は変わりません。`-l ERROR` の指定でトレースの行が増えるため、出力を検査している既存のテストへの影響を着手時に確かめます。
    - 案 B: 案 A に加え、`porter-test` がサービスを開けなかったときに、OS のエラーの内容を、ログ レベルによらず標準エラーへ出すようにします。コマンドの利用者にも理由が見えますが、コマンドの出力の契約と、標準エラーを検査している既存のテストが変わります。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) テストの診断だけを改善する (子プロセスに `-l ERROR` を指定し、待機の失敗時に子プロセスの出力を示す)。
- [ ] B: 案 A に加え、`porter-test` が起動の失敗時に OS のエラーを常に標準エラーへ出すようにする。
- [ ] C: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-05 09:05:30 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-05 09:05: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: コマンドの出力の契約の維持と、変更量の抑制を優先しました。  
理由: 課題の対象は結合テストの診断で、案 A で失敗の理由を特定できるようになります。案 B は、コマンドの利用者の体験を変える別の判断を含みます。

**Related**

[Q-004](#q-004-子プロセスの出力を示す処理の置き場所)

### Q-004 子プロセスの出力を示す処理の置き場所

**Status**

解決済み

**Question**

待機の失敗時に子プロセスの標準出力と標準エラーを示す処理を、どこに置きますか。

**Context**

- **経緯と背景**: [Q-003](#q-003-待ち受けの失敗の診断の範囲) のどの案でも、テストは、待機の失敗時に子プロセスの出力を示す必要があります。子プロセスの制御は、testfw の `framework/testfw/include/processController.h` が提供しています。`tryWaitForOutput()` は、期限切れのときに `false` を返すだけで、出力は示しません。出力は `getStderr()` などで別に取得できます。
- 同じ不足は、`tryWaitForOutput()` を使うほかの app のテストにも当てはまります。
- **各案の具体例**:
    - 案 A: porter のテストの共通ヘッダー (`app/porter/test/include/`) に、待機と失敗時の出力の提示をまとめた補助関数を置き、23 か所の待機を置き換えます。

      ```cpp
      // 例: 失敗時に、子プロセスの標準出力と標準エラーを Google Test の失敗のメッセージへ含める。
      ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 5000));
      ```

      書き込み先は porter に限られます。
    - 案 B: testfw のプロセス制御に、期限切れのときの出力を取得または表示する共通の機能を加え、porter のテストから使います。ほかの app のテストも同じ機能を使えます。testfw のサブモジュール、その文書 (`framework/testfw/docs/process-control-api.md`)、testfw の利用側の全体への影響の確認が加わります。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) porter のテストの共通ヘッダーに補助関数を置く。
- [ ] B: testfw のプロセス制御に共通の機能を加える。
- [ ] C: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-05 09:05:30 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-05 09:05: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: 影響するサブモジュールの最小化と、並行する案件との書き込み先の分離を優先しました。  
理由: 案 A は porter の中で完結し、局所テストだけで確かめられます。案 B は、すべての app のテストの診断を改善できる横断的な効果がありますが、testfw の変更に伴い、確認の範囲が全 app のテストへ広がります。横断的な効果を優先する場合は案 B です。

**Related**

[Q-003](#q-003-待ち受けの失敗の診断の範囲)

### Q-005 p7 の失敗への対処の範囲

**Status**

解決済み

**Question**

`porter-bench` の p7 が接続・登録で失敗する事象への対処を、どこまで行いますか。

**Context**

- **経緯と背景**: 対策元の BL-012 は、p7 を p6 や別の p7 の直後に起動すると、`[P7] stage=connect_or_register failed` (終了コード 1、CSV 0 byte) で失敗することがあるという課題です。過去の記録は、Windows で 3 回、Linux で 1 回です。原因は未調査で、ポートの解放待ちが原因という見方は未検証です。
- **現状のコード** (`app/porter/prod/src/cmd/porter-bench/porter-bench.cc`):
    - サーバーとクライアントの `potr_service_open()` の失敗は、段階とエラーの名前を分けて出力します (4051〜4071 行目の `stage=open_server` と `stage=open_client_N`)。
    - その後の登録のメッセージの送信と、全クライアントの接続・登録の完了の待機は、共通の期限 (`kConnectRecvTimeout`、10 秒) を使います (4080〜4119 行目)。送信が `POTR_ERR_FULL` と `POTR_ERR_DISCONNECTED` 以外で失敗した場合、送信が期限切れになった場合、完了の待機が期限切れになった場合のすべてが、次の 1 行にまとめられます。

      ```cpp
      std::fprintf(stderr, "[P7] stage=connect_or_register failed\n");
      ```

      どのクライアントが、送信、接続、登録のどこで止まったか、最後のエラーが何かは出力されません。
- **各案の違い**:
    - 案 A: 失敗のメッセージを、送信の失敗 (クライアント番号とエラーの名前)、送信の期限切れ、接続の未完了、登録の未完了に分け、止まったクライアントの状態を出力します。そのうえで、単独の p7、p6 から p7、p7 から p7 を、同じポートと別のポートで反復して失敗率を記録し、原因を調べます。原因が特定できた場合の修正は、内容を確認する Q を追加してから行います。
    - 案 B: 失敗のメッセージの分離だけを行います。原因の調査は、次に失敗が起きたときに、分離した出力を使って行います。課題は「診断を追加済み、再発待ち」として残します。
    - 案 C: 測定ごとにポートの範囲を変える回避だけを行います。原因は分からないままです。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) 失敗のメッセージを分離し、連続実行で原因を調べる。
- [ ] B: 失敗のメッセージの分離だけを行い、原因の調査は再発時に行う。
- [ ] C: ポートの範囲を変える回避だけを行う。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-05 09:05:30 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-05 09:05: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: 性能測定の再現性の確保を優先しました。  
理由: 原因が分からないまま待機や回避を足すと、解消したかどうかを判定できません。メッセージの分離は、案 A と案 B に共通の土台です。案 A の反復の実行は、ほかのビルドやテストと CPU を取り合うため、実行の時間帯を統括が調整します。反復で再現しなかった場合は、案 B と同じ状態で完了とし、その旨を残課題一覧に記録します。

**Related**

[Q-006](#q-006-p7-の原因調査の実行環境)

### Q-006 p7 の原因調査の実行環境

**Status**

解決済み

**Question**

[Q-005](#q-005-p7-の失敗への対処の範囲) で原因の調査を行う場合、反復の実行をどの環境で行いますか。

**Context**

- **経緯と背景**: p7 の失敗の過去の記録は、Windows が 3 回、Linux が 1 回で、Windows の方が多く起きています。一方、エージェントが自走できる環境は Linux (WSL) です。Windows での実行は、Windows 側のセッションへの依頼が必要で、そのセッションは案件 261204-managed-system を担当しています。
- [Q-005](#q-005-p7-の失敗への対処の範囲) で案 B または案 C を選んだ場合は、この Q の回答は使いません。
- **各案の違い**:
    - 案 A: Linux (WSL) だけで反復します。Windows では、失敗のメッセージの分離が動作することを CI のビルドとテストで確かめるにとどめます。Windows で多い事象のため、Linux で再現せず、原因が特定できない可能性があります。
    - 案 B: Linux に加え、Windows 側のセッションにも同じ反復を依頼します。Windows 側のセッションの空きを待つため、完了が遅れます。

**Answer**

選択方式: 単一選択

- [ ] A: (推奨) Linux (WSL) だけで反復する。
- [x] B: Windows 側のセッションにも反復を依頼する。
- [ ] C: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-05 09:05:30 JST

**Assessment**

選択は B です (推奨は A)。Linux に加え、Windows 側のセッションにも p7 の反復の実行を依頼します。案件 261204-managed-system も WSL 側が指揮するため、Windows 側のセッションの作業の順序は統括が調整します。未解決事項はなく、解決済みとします。

**History**

- 2026-12-05 09:05: 回答 (B)。解決済み。

**Recommendation**

推奨: A  
優先した基準: エージェントが自走できることと、並行する案件を止めないことを優先しました。  
理由: 失敗のメッセージを分離しておけば、今後の Windows の性能測定で失敗が起きたときに、原因の手がかりが残ります。原因の特定の確実さを優先する場合は案 B です。

**Related**

[Q-005](#q-005-p7-の失敗への対処の範囲)

### Q-007 ハイフンを含むコマンドのテストの名前

**Status**

解決済み

**Question**

コマンド名に `Test` を付けた、ハイフンを含むテストのディレクトリ名とファイル名 (19 ディレクトリ) を、どう扱いますか。

**Context**

- **経緯と背景**: [Q-001](#q-001-命名を直す範囲) の回答 (C: porter に加え、cplat とルートの app の不適合も直す) を受けて、最終仕様に載せる不適合の全件を走査しました。[Q-001](#q-001-命名を直す範囲) の Context は、cplat を「`_` が残るテストが 4 件」と示していました。走査の結果、`_` を含む名前は記載のとおりでしたが、件数を示していない形が見つかりました。この Q は、そのうちハイフンを含むコマンドのテストの名前を扱います。残りは [Q-008](#q-008-先頭が大文字のスイート名)、[Q-009](#q-009-複数のスイートを持つファイルの分割)、[Q-010](#q-010-例示用のテストの名前) で扱います。
- **走査の方法**: 2026-12-05 の作業ツリー (ルート 5b6312c5、porter 024d068、cplat 55a19892、testfw ccd54c1) で、Git 管理下の `test/` 配下にあり `TEST` 系のマクロを含む `.cc` の 370 本を、正規表現で調べました。マクロで包んだスイートの定義は検出できません。
- **走査の結果の全体**:

    | 形 | 件数 | 例 | 扱う Q |
    | --- | --- | --- | --- |
    | `_` を含むディレクトリ名やファイル名 | porter 4 か所、cplat 4 ディレクトリ (`.cc` は 7 本)、`override-sample` 1 ディレクトリ | `auth_test`、`trace_etwTest`、`libbase_lifecycleTest` | [Q-001](#q-001-命名を直す範囲) (直すと回答済み) |
    | ハイフンを含むディレクトリ名とファイル名 (コマンドのテスト) | cplat 12 ディレクトリ、ルートの app 7 ディレクトリ | `argparser-sampleTest/argparser-sampleTest.cc` とスイート `argparser_sampleTest` | この Q |
    | 先頭が大文字のスイート名 | `struct-meta` 3 本、`process-orchestration-sample` 1 本 | `JsonDecodeTest`、`IpcBackendTest` | [Q-008](#q-008-先頭が大文字のスイート名) |
    | 名前は適合していて、1 ファイルに複数のスイート | porter 4 本、cplat 14 本 | `potrSendThreadTest.cc` に 4 スイート | [Q-009](#q-009-複数のスイートを持つファイルの分割) |
    | 例示用のテスト (`tutorial` と `subfolder-sample`) | 3 ディレクトリ、7 本 | `param-test/param-test1.cc`、`static-access/static-access.cc` | [Q-010](#q-010-例示用のテストの名前) |

    cjson、sqlite、lua、zlib、openssl、testfw のテストには、どの形も見つかりません。
- **この Q の対象 (19 ディレクトリ)**: いずれも、対象ソースがコマンドの `.c` で、ソースのファイル名がハイフンを含みます (例: `app/cplat/prod/src/cmd/argparser-sample/argparser-sample.c`)。テストは、ディレクトリ名とファイル名を「ソースのファイル名 + `Test`」とし、スイート名は `-` を `_` に置き換えています (C++ の識別子にハイフンを使えないため)。

    | 場所 | ディレクトリ |
    | --- | --- |
    | `app/cplat/test/src/cmd/` (12) | `argparser-sampleTest`、`bench-hashtableTest`、`bench-ioTest`、`bench-tracerTest`、`compress-cliTest`、`etw-viewerTest`、`eventlog-registerTest`、`hashtable-required-sizeTest`、`pinned-promptTest`、`show-ui-languageTest`、`string-catalog-filter-required-sizeTest`、`trace-cliTest` |
    | `app/calc/test/src/cmd/` (1) | `shared-and-static-calcTest` (スイートは `shared_and_static_addTest`) |
    | `app/override-sample/test/src/cmd/` (2) | `override-sampleTest`、`override-sampleIoTest` |
    | `app/service-sample/test/src/cmd/` (1) | `service-sampleTest` (スイートは `serviceSampleTest`) |
    | `app/string-catalog-sample/test/src/cmd/` (3) | `string-catalog-command-sampleTest`、`string-catalog-filter-sampleTest`、`string-catalog-library-sampleTest` |

    これらのディレクトリ名は、makefile、CI、正本文書のどこからも名前で参照されていません (`git grep` で確認)。
- **規範との関係**: `framework/testfw/docs/how-to-test.md` の 90 行目は、ディレクトリ名を「対象ソースのファイル名を lowerCamelCase 化して `Test` を付けた名前」と定めています。この文面に従うと、`argparser-sample.c` のテストは `argparserSampleTest` です。[Q-002](#q-002-命名の規則の明記) で明記する文面 (ファイル名とスイート名は lowerCamelCase で末尾に `Test`) をそのまま加えると、この 19 ディレクトリは規則に合わないテストとして残ります。
- **各案の具体例**:

    ```text
    案 A: 改名する
    app/cplat/test/src/cmd/argparserSampleTest/argparserSampleTest.cc   TEST_F(argparserSampleTest, ...)

    案 B: 改名せず、規則に明記する
    app/cplat/test/src/cmd/argparser-sampleTest/argparser-sampleTest.cc TEST_F(argparser_sampleTest, ...)
    how-to-test.md に追記する趣旨:
      対象ソースのファイル名がハイフンを含む場合 (コマンドなど) は、ディレクトリ名とファイル名を
      「ソースのファイル名 + Test」とし、スイート名はハイフンをアンダースコアに置き換えた名前とします。
    ```

    - 案 A は、cplat の改名が 4 ディレクトリから 16 ディレクトリに増えます。テスト エビデンスのスイート名とディレクトリ名も変わります。
    - 案 B の場合も、`calc` と `service-sample` のスイート名は、明記する規則に合わせて直します (`shared_and_static_calcTest`、`service_sampleTest`)。
    - 案 C は、何も変えず、この案件の残課題一覧へ送ります。[Q-002](#q-002-命名の規則の明記) で明記する規則と合わないテストが 19 ディレクトリ残ります。

**Answer**

選択方式: 単一選択

- [ ] A: lowerCamelCase に改名する (`argparserSampleTest`。スイート名も同じ名前にする)。
- [x] B: (推奨) 改名せず、ハイフンを含むソースのテストの名前の規則を `how-to-test.md` に明記する。
- [ ] C: 今回は対象外とし、残課題一覧へ送る。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足: ソース ファイル名+Test であれば問題ないので、B

回答者: Tetsuo Honda  
回答日時: 2026-12-05 16:26:48 JST

**Assessment**

選択は B (推奨) です。補足は「ソース ファイル名+Test であれば問題ないので、B」です。ハイフンを含むソースのテストは、ディレクトリ名とファイル名を「ソースのファイル名 + `Test`」とし、スイート名はハイフンをアンダースコアに置き換えた名前とする規則を `how-to-test.md` に明記します。`calc` と `service-sample` のスイート名は、この規則に合わせて直します。未解決事項はなく、解決済みとします。

**History**

- 2026-12-05 16:26: 回答 (B、補足あり)。解決済み。

**Recommendation**

推奨: B  
優先した基準: 対象ソースの名前とテストの名前の対応の維持を優先し、次に変更量の抑制を優先しました。  
理由: いまの名前は、ソースのファイル名から機械的に導け、19 ディレクトリでほぼ一貫しています。案 B は、この慣行を規則として明記するもので、規則に合わないテストが残りません。命名の形を 1 つに統一することを優先する場合は案 A です。案 A は、cplat への書き込みが増え、案件 261204-managed-system や 261205-process-orchestration-sample-backlog-phase3 とのコミットの順序の調整の対象が広がります。

**Related**

[Q-001](#q-001-命名を直す範囲)、[Q-002](#q-002-命名の規則の明記)、[Q-008](#q-008-先頭が大文字のスイート名)、[Q-009](#q-009-複数のスイートを持つファイルの分割)、[Q-010](#q-010-例示用のテストの名前)

### Q-008 先頭が大文字のスイート名

**Status**

解決済み

**Question**

先頭が大文字のスイート名 (`struct-meta` の 3 本と `process-orchestration-sample` の 1 本) を、この案件で lowerCamelCase に直しますか。

**Context**

- **経緯と背景**: [Q-007](#q-007-ハイフンを含むコマンドのテストの名前) と同じ全件の走査で見つかった形です。ディレクトリ名とファイル名は規範に合っていますが、スイート名の先頭が大文字で、ファイル名と一致しません。[Q-001](#q-001-命名を直す範囲) の Context には記載していませんでした。
- **対象**:

    | ファイル | スイート (テストの件数) |
    | --- | --- |
    | `app/struct-meta/test/src/jsonDecodeTest/jsonDecodeTest.cc` | `JsonDecodeTest` (9)、`jsonDecodeTest` (2) |
    | `app/struct-meta/test/src/jsonEncodeTest/jsonEncodeTest.cc` | `JsonEncodeTest` (6)、`jsonEncodeTest` (2) |
    | `app/struct-meta/test/src/structMetaPatchTest/structMetaPatchTest.cc` | `StructMetaPatchTest` (18) |
    | `app/process-orchestration-sample/test/src/libprocess_orchestrationTest/ipcUnitTest/ipcUnitTest.cc` | `IpcBackendTest` (12)、`IpcLinuxRawTest` (3)、`ipcUnitTest` (1) |

- **現状のコード** (`jsonDecodeTest.cc` の 119 行目、`ipcUnitTest.cc` の 126 行目):

    ```cpp
    TEST(JsonDecodeTest, DecodesEachIntegerWidth)

    class IpcBackendTest : public ::testing::TestWithParam<pos_ipc_backend>
    ```

- **並行する案件との重なり**: `ipcUnitTest.cc` は、汎用 IPC のテストです。案件 261205-process-orchestration-sample-backlog-phase3 は、汎用 IPC を cplat の別 DLL (`cplat_ipc`) へ移すと決めており、このテストも移設や書き換えの対象になる可能性があります。この案件で先に直すと、同じファイルを 2 つの案件が変えるため、コミットの順序の調整が要ります。
- **各案の違い**:
    - 案 A: 4 本とも直します。`struct-meta` は、スイート名を `jsonDecodeTest` などへそろえます。`ipcUnitTest.cc` は 3 スイートのため、スイートごとのファイルへの分割 (例: `ipcBackendTest.cc`、`ipcLinuxRawTest.cc`) を伴います。テスト エビデンスのスイート名が変わります。
    - 案 B: `struct-meta` の 3 本だけを直します。`ipcUnitTest.cc` は、案件 261205-process-orchestration-sample-backlog-phase3 の移設の中で、新しい規則に合わせて直すよう、その案件へ引き継ぎます。
    - 案 C: どれも直さず、この案件の残課題一覧へ送ります。[Q-002](#q-002-命名の規則の明記) で明記する規則と合わないテストが 4 本残ります。

**Answer**

選択方式: 単一選択

- [x] A: 4 本とも、この案件で直す。
- [ ] B: (推奨) `struct-meta` の 3 本をこの案件で直し、`ipcUnitTest.cc` は案件 261205-process-orchestration-sample-backlog-phase3 の移設の中で直す。
- [ ] C: 今回は対象外とし、残課題一覧へ送る。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-05 16:26:48 JST

**Assessment**

選択は A です。4 本ともこの案件で直します。`ipcUnitTest.cc` は 3 スイートのため、スイートごとのファイルへ分割します。このファイルは、案件 261205-process-orchestration-sample-backlog-phase3 の移設の対象でもあるため、コミットの順序 (この案件の直しを先に入れ、移設の側はその後の版を移す、など) を最終仕様の案で示します。未解決事項はなく、解決済みとします。

**History**

- 2026-12-05 16:26: 回答 (A)。解決済み。

**Recommendation**

推奨: B  
優先した基準: 明記する規則と実装の一致を優先し、次に、並行する案件との同じファイルへの書き込みの重なりを避けることを優先しました。  
理由: [Q-001](#q-001-命名を直す範囲) の回答はルートの app の不適合も直すというもので、`struct-meta` の 3 本はほかの案件と重なりません。`ipcUnitTest.cc` は移設の対象になる可能性があり、移設の前に直すと作業が二重になります。移設の範囲がこのテストに及ばなかった場合は、その案件の残課題として扱います。

**Related**

[Q-001](#q-001-命名を直す範囲)、[Q-002](#q-002-命名の規則の明記)、[Q-007](#q-007-ハイフンを含むコマンドのテストの名前)、[Q-009](#q-009-複数のスイートを持つファイルの分割)

### Q-009 複数のスイートを持つファイルの分割

**Status**

解決済み

**Question**

名前は規範に合っていて、1 ファイルに複数のスイートを持つテスト ファイル (porter 4 本、cplat 14 本) を、この案件でスイートごとのファイルへ分割しますか。

**Context**

- **経緯と背景**: [Q-007](#q-007-ハイフンを含むコマンドのテストの名前) と同じ全件の走査で見つかった形です。`framework/testfw/docs/how-to-test.md` の 98 行目は、すでに「テスト ファイル名とスイート名 (`TEST_F` の第 1 引数) は一致させ、1 ファイルに 1 スイートのみを配置します」と明記しています。次のファイルは、ファイル名、ディレクトリ名、スイート名のどれも lowerCamelCase ですが、この規則に合いません。[Q-001](#q-001-命名を直す範囲) は命名を直す範囲を問うており、porter の次の 4 本は「4 か所」に含めていませんでした。
- **対象**:

    | 場所 | ファイル (スイートの数) |
    | --- | --- |
    | `app/porter/test/src/libporter/` (4 本) | `potrRecvThreadTest.cc` (2)、`potrSendQueueTest.cc` (2)、`potrSendThreadTest.cc` (4)、`potrServiceOpenTest.cc` (3) |
    | `app/cplat/test/src/libcplatTest/` (13 本) | `accountLsaWindowsTest.cc` (2)、`accountTokenLinuxTest.cc` (2)、`errorTest.cc` (2)、`stdioTempTest.cc` (2)、`uiLanguageTest.cc` (2)、`endpointTest.cc` (2)、`pinnedPromptTest.cc` (4)、`promptEditTest.cc` (3)、`serviceLinuxTest.cc` (3)、`serviceWindowsTest.cc` (2)、`stringCatalogFilterSourceTest.cc` (2)、`traceTest.cc` (2)、`traceFileCoverageTest.cc` (2) |
    | `app/cplat/test/src/integration/` (1 本) | `etwSessionIntegrationTest.cc` (2) |

    例: `potrSendThreadTest.cc` は、`potrSendThreadTest` (15 件)、`potrSendThreadTcpTest` (12 件)、`potrSendThreadTcpBatchTest` (10 件)、`potrSendThreadUdpBatchTest` (12 件) の 4 スイートを持ちます。
- [Q-001](#q-001-命名を直す範囲) の回答で改名する `auth_test.cc` (4 スイート) は、同じ Q の Context で、スイートごとのファイルに分割すると示しています。cplat の `trace_fileTest/` の `traceFileCoverageTest.cc` は、ディレクトリの改名で触るファイルです。
- cplat の `serviceLinuxTest.cc` と `serviceWindowsTest.cc` は、案件 261205-service-dispatcher-testfw-mock が変更する可能性があるテストです。分割する場合は、その案件とのコミットの順序の調整が要ります。
- **各案の違い**:
    - 案 A: 18 本をすべて分割します。共通のフィクスチャや補助関数をヘッダーへ移す作業が生じ、変更は 40 本を超えるファイルに広がります。cplat の Windows 専用のテスト (`accountLsaWindowsTest.cc`、`serviceWindowsTest.cc`、`etwSessionIntegrationTest.cc`) は、Windows での確認が要ります。
    - 案 B: この案件では分割せず、残課題一覧へ送ります。`how-to-test.md` の既存の規則に合わないファイルが 18 本残ります。
    - 案 C: [Q-001](#q-001-命名を直す範囲) の改名で触るディレクトリにあるファイル (`traceFileCoverageTest.cc` の 1 本) だけを分割し、残りの 17 本は残課題一覧へ送ります。

**Answer**

選択方式: 単一選択

- [x] A: 18 本を、この案件ですべて分割する。
- [ ] B: (推奨) この案件では分割せず、残課題一覧へ送る。
- [ ] C: 改名で触るディレクトリの 1 本だけを分割し、残りは残課題一覧へ送る。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-05 16:26:48 JST

**Assessment**

選択は A です。複数のスイートを持つ 18 本を、この案件ですべてスイートごとのファイルへ分割します。共通のフィクスチャや補助関数の置き場所、Windows 専用のテスト (`accountLsaWindowsTest.cc`、`serviceWindowsTest.cc`、`etwSessionIntegrationTest.cc`) の Windows での確認、案件 261204-managed-system と 261205-service-dispatcher-testfw-mock とのコミットの順序は、最終仕様の案で示します。未解決事項はなく、解決済みとします。

**History**

- 2026-12-05 16:26: 回答 (A)。解決済み。

**Recommendation**

推奨: B  
優先した基準: 案件の範囲 (命名と診断) の維持と、並行する案件との書き込み先の重なりを避けることを優先しました。  
理由: 分割は命名とは別の規則への対応で、フィクスチャの共有の整理を伴うため、改名よりも変更が大きくなります。cplat の 14 本は、案件 261204-managed-system や 261205-service-dispatcher-testfw-mock が変えるテストと重なる可能性があります。規則と実装の一致を早くそろえることを優先する場合は案 A です。

**Related**

[Q-001](#q-001-命名を直す範囲)、[Q-007](#q-007-ハイフンを含むコマンドのテストの名前)、[Q-008](#q-008-先頭が大文字のスイート名)

### Q-010 例示用のテストの名前

**Status**

解決済み

**Question**

`tutorial` と `subfolder-sample` の例示用のテスト (3 ディレクトリ、7 本) の名前を、どう扱いますか。

**Context**

- **経緯と背景**: [Q-007](#q-007-ハイフンを含むコマンドのテストの名前) と同じ全件の走査で見つかった形です。[Q-001](#q-001-命名を直す範囲) の Context は、ルートの app の不適合の例に `tutorial` の `param-test1.cc` を挙げていました。`tutorial` と `subfolder-sample` のテストは、testfw や makefw の機能の使い方を示す例です。名前を規範に合わせると、正本文書と設定の参照も変わります。
- **対象**:

    | ディレクトリ | ファイルとスイート | 規範と合わない点 |
    | --- | --- | --- |
    | `app/tutorial/test/src/param-test/` | `param-test1.cc` (`ParamTest1Test`)、`param-test2.cc` (`ParamTest2Test`)、`param-test3.cc` (`ParamTest3Test`) | ディレクトリ名とファイル名がハイフンを含み、`Test` で終わらない。スイート名の先頭が大文字で、ファイル名と不一致 |
    | `app/tutorial/test/src/static-access/` | `static-access.cc` (`test_static_access`) | ディレクトリ名とファイル名がハイフンを含み、`Test` で終わらない。スイート名が snake_case |
    | `app/subfolder-sample/test/src/libsubfolder-sampleTest/subfolder-sampleTest/` | `subfolder-sampleTest.cc` (`subfolder_sampleTest`)、`subfolder_a/subfolder-sampleTest_a.cc` (`subfolder_sampleTest_a`)、`subfolder_b/subfolder-sampleTest_b.cc` (`subfolder_sampleTest_b`) | ファイル名とスイート名がハイフンを含み、2 本は `_a` と `_b` で終わる |

- **名前への参照**:
    - `framework/testfw/docs/how-to-test.md` の 161 行目は、「静的関数を扱うテストは、`app/example/test/src/static-access/` のように専用ディレクトリへ配置します」と、`static-access` の名前を例に挙げています。
    - `.vscode/c_cpp_properties.json` の 65 行目と 145 行目は、`app/tutorial/test/src/static-access/sample-static-lib` を参照します。
    - `app/tutorial/README.md` の 10 行目は、`test/src/static-access/README.md` へリンクしています。
    - `subfolder-sample` は、テスト ディレクトリの下のサブフォルダー (`subfolder_a`、`subfolder_b`) のコンパイルを示す例です。
- **各案の具体例**:

    ```text
    案 A: 規範に合わせる (名前は例)
    app/tutorial/test/src/paramTest/paramTest1Test.cc           TEST_P(paramTest1Test, ...)
    app/tutorial/test/src/staticAccessTest/staticAccessTest.cc  TEST_F(staticAccessTest, ...)
    how-to-test.md の 161 行目、.vscode/c_cpp_properties.json、app/tutorial/README.md も更新

    案 B: 名前は変えず、規則に例外を明記する
    how-to-test.md に追記する趣旨:
      tutorial と subfolder-sample の例示用のテストは、命名の規則の対象外とします。
    ```

    - 案 C は、何も変えず、この案件の残課題一覧へ送ります。[Q-002](#q-002-命名の規則の明記) で明記する規則と合わないテストが 7 本残ります。
    - `param-test` は対象ソースを持たないため、ディレクトリ名の規則 (対象ソースのファイル名から導く) をそのまま当てはめられません。案 A を選ぶ場合は、新しい名前の一覧を最終仕様で示します。`subfolder-sample` の扱いは、[Q-007](#q-007-ハイフンを含むコマンドのテストの名前) の回答 (ハイフンを含む名前の規則) とそろえます。

**Answer**

選択方式: 単一選択

- [x] A: 規範に合わせて改名し、参照 (`how-to-test.md`、`.vscode/c_cpp_properties.json`、`app/tutorial/README.md`) も更新する。
- [ ] B: 名前は変えず、例示用のテストを規則の対象外とすることを `how-to-test.md` に明記する。
- [ ] C: 今回は対象外とし、残課題一覧へ送る。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-05 16:26:48 JST

**Assessment**

選択は A です。例示用のテストも規範に合わせて改名し、参照 (`how-to-test.md`、`.vscode/c_cpp_properties.json`、`app/tutorial/README.md`) も更新します。対象ソースを持たない `param-test` の新しい名前は、一覧を最終仕様の案で示します。`subfolder-sample` は、Q-007 の回答の規則 (ソースのファイル名 + `Test`、スイート名はハイフンをアンダースコアに置き換え) にそろえます。未解決事項はなく、解決済みとします。

**History**

- 2026-12-05 16:26: 回答 (A)。解決済み。

**Recommendation**

推奨: なし  
優先した基準: 示せません。  
理由: 判断は、例示用のテストを「規範に沿う書き方の見本」と位置づけるか、「機能の使い方だけを示す例」と位置づけるかで決まります。この位置づけを定めた資料が見つからず、どちらを優先するかの根拠が不足しているため、推奨案を示しません。見本と位置づける場合は案 A、機能の例と位置づける場合は案 B が整合します。[Q-001](#q-001-命名を直す範囲) の Context が `param-test1.cc` を不適合の例に挙げていたことは、案 A の側の材料です。`how-to-test.md` が `static-access/` の名前を置き場所の例として示していることは、案 B の側の材料です。

**Related**

[Q-001](#q-001-命名を直す範囲)、[Q-002](#q-002-命名の規則の明記)、[Q-007](#q-007-ハイフンを含むコマンドのテストの名前)
