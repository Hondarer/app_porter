<!--
生成元: agree-before-implement スキル
文書種別: 検討用 Markdown (discussion)
最終更新日時: 2026-12-08 05:44:29 JST
最終更新エージェント: claude code (Opus 5.5) / セッション ID: session_01KJc53QX58Mr98Ysb42caFt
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

[Q-001](#q-001-命名を直す範囲)、[Q-002](#q-002-命名の規則の明記)、[Q-007](#q-007-ハイフンを含むコマンドのテストの名前)、[Q-011](#q-011-param-test-の新しい名前)、[Q-012](#q-012-static-access-の新しい名前)、[Q-013](#q-013-subfolder-sample-のテストの新しい名前)

### Q-011 param-test の新しい名前

**Status**

解決済み

**Question**

`app/tutorial/test/src/param-test/` のディレクトリ、ファイル、スイートの新しい名前を、どれにしますか。

**Context**

- **経緯と背景**: [Q-010](#q-010-例示用のテストの名前) の回答 (A: 規範に合わせて改名する) で、例示用のテストを改名すると決まりました。新しい名前そのものは決まっていません。最終仕様の案は名前を仮に置いていますが、複数の付け方があるため確認します。
- **現状** (ルート 71e500cb の作業ツリー):

    | ファイル | スイート | ファイルの中で定義している試験対象のクラス |
    | --- | --- | --- |
    | `param-test/param-test1.cc` | `ParamTest1Test` (`TEST_P`、1 件) | `ParamTest1` |
    | `param-test/param-test2.cc` | `ParamTest2Test` (`TEST_P`、1 件) | `ParamTest2` |
    | `param-test/param-test3.cc` | `ParamTest3Test` (`TEST_P`、1 件) | `ParamTest3` |

    ディレクトリには `makefile` だけがあり、`makepart.mk` はありません。対象ソース (`TEST_SRCS`) を持たないため、「対象ソースのファイル名から導く」というディレクトリ名の規則を当てはめられません。`param-test` という名前は、makefile、CI、正本文書のどこからも参照されていません (`git grep` で確認)。
- **各案の具体例**:

    ```text
    案 A: いまの名前を lowerCamelCase にして Test を付ける (ファイルの中のクラス名に Test を付けた形)
    app/tutorial/test/src/paramTest/paramTest1Test.cc   TEST_P(paramTest1Test, ...)
    app/tutorial/test/src/paramTest/paramTest2Test.cc   TEST_P(paramTest2Test, ...)
    app/tutorial/test/src/paramTest/paramTest3Test.cc   TEST_P(paramTest3Test, ...)

    案 B: Test の重なりを避けた名前にする
    app/tutorial/test/src/paramTest/param1Test.cc       TEST_P(param1Test, ...)
    app/tutorial/test/src/paramTest/param2Test.cc       TEST_P(param2Test, ...)
    app/tutorial/test/src/paramTest/param3Test.cc       TEST_P(param3Test, ...)
    ```

    どちらの案も、ファイルの中の試験対象のクラス (`ParamTest1` など) の名前は変えません。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) ディレクトリを `paramTest`、ファイルとスイートを `paramTest1Test`、`paramTest2Test`、`paramTest3Test` にする。
- [ ] B: ディレクトリを `paramTest`、ファイルとスイートを `param1Test`、`param2Test`、`param3Test` にする。
- [ ] C: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 11:18:24 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 11:18: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: いまの名前との対応が分かることと、変更量の抑制を優先しました。  
理由: 案 A は、いまのスイート名の先頭を小文字にするだけで、試験対象のクラス名 (`ParamTest1`) に `Test` を付けた形のままです。案 B は名前が短くなりますが、試験対象のクラス名との対応が崩れます。

**Related**

[Q-010](#q-010-例示用のテストの名前)

### Q-012 static-access の新しい名前

**Status**

解決済み

**Question**

`app/tutorial/test/src/static-access/` のディレクトリ、ファイル、スイートの新しい名前を、どれにしますか。

**Context**

- **経緯と背景**: [Q-010](#q-010-例示用のテストの名前) の回答 (A) で改名すると決まりました。[Q-010](#q-010-例示用のテストの名前) の Context は、名前の例として `staticAccessTest` を挙げていました。一方、このテストには対象ソースがあり、規範の文面に従うと別の名前になります。
- **現状**: ファイルは `static-access/static-access.cc`、スイートは `test_static_access` (`TEST_F`、1 件) です。`makepart.mk` の `TEST_SRCS` は `sample-static-lib/samplestatic.c` です。
- **規範** (`framework/testfw/docs/how-to-test.md` の 90〜91 行目): 「テスト ディレクトリ名は、対象ソースのファイル名を lowerCamelCase 化して `Test` を付けた名前とします。対象ソースが担う代表的な関数名や機能名をディレクトリ名にしません。」
- **名前への参照**: `how-to-test.md` の 161 行目 (静的関数のテストの置き場所の例)、`app/tutorial/README.md` の 10 行目、`static-access/README.md` と `static-access/sample-static-lib/README.md`、`static-access/makepart.mk` の 7 行目 (`INCDIR`)、`.vscode/c_cpp_properties.json` の 65 行目と 145 行目。どの案でも、これらを新しい名前に更新します。
- **各案の具体例**:

    ```text
    案 A: 対象ソースのファイル名から導く
    app/tutorial/test/src/samplestaticTest/samplestaticTest.cc   TEST_F(samplestaticTest, ...)

    案 B: いまの名前 (機能名) を lowerCamelCase にする
    app/tutorial/test/src/staticAccessTest/staticAccessTest.cc   TEST_F(staticAccessTest, ...)
    ```

    案 B は、チュートリアルの主題 (static へのアクセス) が名前から分かりますが、規範の「機能名をディレクトリ名にしません」に合いません。案 B を選ぶ場合は、例示用のテストの例外として扱うことになります。

**Answer**

選択方式: 単一選択

- [ ] A: (推奨) `samplestaticTest/samplestaticTest.cc`、スイート `samplestaticTest` にする。
- [x] B: `staticAccessTest/staticAccessTest.cc`、スイート `staticAccessTest` にする。
- [ ] C: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 11:18:24 JST

**Assessment**

選択は B です。推奨と異なり、`staticAccessTest/staticAccessTest.cc` (スイート `staticAccessTest`) にします。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 11:18: 回答 (B)。解決済み。

**Recommendation**

推奨: A  
優先した基準: 規範の文面との一致を優先しました。  
理由: [Q-010](#q-010-例示用のテストの名前) の回答は、例示用のテストも規範に合わせるというものです。対象ソースがあるため、規範の規則をそのまま当てはめられます。チュートリアルの主題は、ディレクトリの `README.md` と `how-to-test.md` の説明で伝えられます。

**Related**

[Q-010](#q-010-例示用のテストの名前)

### Q-013 subfolder-sample のテストの新しい名前

**Status**

解決済み

**Question**

`app/subfolder-sample/` のテストのディレクトリ、ファイル、スイートの新しい名前を、どれにしますか。

**Context**

- **経緯と背景**: [Q-010](#q-010-例示用のテストの名前) の回答 (A) で改名すると決まりました。[Q-010](#q-010-例示用のテストの名前) の Assessment は、「`subfolder-sample` は、Q-007 の回答の規則 (ソースのファイル名 + `Test`、スイート名はハイフンをアンダースコアに置き換え) にそろえます」としています。最終仕様の作成の際にソースを確かめたところ、この記載は実態と食い違っていました。
- **食い違いの内容**: このテストの対象ソースは、ライブラリ `libsubfolder-sample` の 3 本で、どのファイル名もハイフンを含みません。ハイフンを含むのはライブラリ名です。

    | テストのファイル | スイート (1 件ずつ) | `TEST_SRCS` |
    | --- | --- | --- |
    | `libsubfolder-sampleTest/subfolder-sampleTest/subfolder-sampleTest.cc` | `subfolder_sampleTest` | `prod/libsrc/libsubfolder-sample/func.c` |
    | 同 `subfolder_a/subfolder-sampleTest_a.cc` | `subfolder_sampleTest_a` | `prod/libsrc/libsubfolder-sample/subfolder_a/func_a.c` |
    | 同 `subfolder_b/subfolder-sampleTest_b.cc` | `subfolder_sampleTest_b` | `prod/libsrc/libsubfolder-sample/subfolder_b/func_b.c` |

    サブフォルダーの `makelocal.mk` は `NO_LINK = 1` で、3 本のソースとテストを 1 つの実行ファイルにまとめます。テスト ディレクトリの下のサブフォルダーのコンパイルを示す例です。このため、「ソースのファイル名 + `Test`」をそのまま当てはめると、ディレクトリ名は `funcTest` になります。
- **各案の具体例**:

    ```text
    案 A: ディレクトリ名は保ち、ファイル名とスイート名の末尾を Test にそろえる
    subfolder-sampleTest/subfolder-sampleTest.cc                TEST(subfolder_sampleTest, ...)    (変更なし)
    subfolder-sampleTest/subfolder_a/subfolder-sampleATest.cc   TEST(subfolder_sampleATest, ...)
    subfolder-sampleTest/subfolder_b/subfolder-sampleBTest.cc   TEST(subfolder_sampleBTest, ...)

    案 B: 対象ソースのファイル名から導く
    funcTest/funcTest.cc                 TEST(funcTest, ...)
    funcTest/subfolder_a/funcATest.cc    TEST(funcATest, ...)
    funcTest/subfolder_b/funcBTest.cc    TEST(funcBTest, ...)

    案 C: 名前を変えない
    いまの名前のまま。_a と _b で終わるファイル名とスイート名が、明記する規則に合わないテストとして残る
    ```

    - 案 A は、ライブラリ名に `Test` を付けたいまのディレクトリ名を、ハイフンを含む名前の規則に準じて保ちます。単一の対象ソースを持たないテストとして扱います。
    - 案 B は、規範の文面どおりです。ディレクトリ名から、サブフォルダーの例であることが分からなくなります。サブフォルダー名 (`subfolder_a`、`subfolder_b`) は、製品側のソースの配置に合わせた名前のため、どの案でも変えません。
    - 案 C は、[Q-010](#q-010-例示用のテストの名前) の回答 (改名する) と合わないため、選ぶ場合は例外として規範に明記するか、残課題一覧へ送ることになります。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) ディレクトリ名を保ち、`subfolder-sampleATest.cc` (`subfolder_sampleATest`) と `subfolder-sampleBTest.cc` (`subfolder_sampleBTest`) にする。
- [ ] B: 対象ソースから導き、`funcTest/funcTest.cc`、`funcATest.cc`、`funcBTest.cc` にする。
- [ ] C: 名前を変えない。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 11:18:24 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 11:18: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: 例の主題 (サブフォルダーのコンパイル) が名前から分かることと、変更量の抑制を優先しました。  
理由: このテストは 3 本のソースを 1 つの実行ファイルで試験するため、1 本のソースの名前をディレクトリ名にすると、残りの 2 本との対応が崩れます。案 A は、末尾が `Test` でない 2 本だけを直します。規範の文面との一致を優先する場合は案 B です。

**Related**

[Q-007](#q-007-ハイフンを含むコマンドのテストの名前)、[Q-010](#q-010-例示用のテストの名前)

### Q-014 p7 の反復の回数

**Status**

解決済み

**Question**

p7 の原因の調査で、1 つの並びを 1 つの環境で何回反復しますか。

**Context**

- **経緯と背景**: [Q-005](#q-005-p7-の失敗への対処の範囲) の回答 (A) で、単独の p7、p6 から p7、p7 から p7 を、同じポートと別のポートで反復して失敗率を記録すると決まりました。[Q-006](#q-006-p7-の原因調査の実行環境) の回答 (B) で、Linux (WSL) と Windows の両方で行うと決まりました。回数は決まっていません。
- **並び**: 単独、p6 から p7 (同じポート)、p6 から p7 (別のポート)、p7 から p7 (同じポート)、p7 から p7 (別のポート) の 5 つです。
- **過去の記録** (対策元の残課題一覧の BL-012): Windows の単独の起動 10 回は成功しました。連続した起動での失敗は、Windows で 3 回、Linux で 1 回です。失敗したときの試行の総数は記録がなく、失敗の頻度は分かっていません。
- **所要時間**: p7 の 1 回の所要時間は確かめていません。1 回あたりの打ち切り時間の既定値は 60 秒です (`app/porter/docs/performance-measurement.md` の `--run-timeout-s`)。反復は CPU を取り合うため、ほかのビルドやテストと同時に実行しません。Windows の分は、Windows 側のセッションの時間を使います。
- **各案の規模**:

    | 案 | 並びごとの回数 | 環境ごとの起動の組 | 2 つの環境の合計 |
    | --- | --- | --- | --- |
    | A | 20 回 | 100 | 200 |
    | B | 10 回 | 50 | 100 |
    | C | 50 回 | 250 | 500 |

    失敗の頻度が低い場合、回数が少ないと再現しないまま終わる可能性があります。再現しなかった場合は、[Q-005](#q-005-p7-の失敗への対処の範囲) の回答のとおり、診断を追加済みで再発待ちの状態で完了とします。

**Answer**

選択方式: 単一選択

- [ ] A: 並びごとに 20 回 (環境ごとに 100)。
- [ ] B: 並びごとに 10 回 (環境ごとに 50)。
- [x] C: 並びごとに 50 回 (環境ごとに 250)。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 11:18:24 JST

**Assessment**

選択は C です。反復は並びごとに 50 回 (環境ごとに 250 回) とします。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 11:18: 回答 (C)。解決済み。

**Recommendation**

推奨: なし  
優先した基準: 示せません。  
理由: 失敗の頻度と p7 の 1 回の所要時間が分かっておらず、再現に必要な回数を見積もる根拠が不足しています。最終仕様の案は、過去に成功した単独の 10 回の 2 倍として案 A を仮に置いていますが、根拠のある値ではありません。原因の特定の確実さを優先する場合は回数の多い案、Windows 側のセッションの占有を抑えることを優先する場合は回数の少ない案が整合します。

**Related**

[Q-005](#q-005-p7-の失敗への対処の範囲)、[Q-006](#q-006-p7-の原因調査の実行環境)、[Q-015](#q-015-p7-の反復で使うオプション)

### Q-015 p7 の反復で使うオプション

**Status**

解決済み

**Question**

p7 の原因の調査の反復で、`porter-bench` の p6 と p7 に指定するオプションを、どれにしますか。

**Context**

- **経緯と背景**: [Q-005](#q-005-p7-の失敗への対処の範囲) の回答で反復の並びは決まりましたが、p6 と p7 に指定するオプションは決まっていません。過去に p7 が失敗したときのオプションとポートは、記録が見つかりません。
- **オプションと既定値** (`app/porter/docs/performance-measurement.md` の 56〜79 行目):

    | オプション | p6 の既定値 | p7 の既定値 |
    | --- | --- | --- |
    | `--bytes` | 1000 | 1000 |
    | `--count` | 10000 | 10000 |
    | `--warmup` | 1000 | 1000 |
    | `--receivers` / `--clients` | 受信者 3 | クライアント 4 |
    | `--stalled-clients` | - | 1 |
    | `--port` | 19000 | 19000 |

    同じ文書の 149 行目は、p7 の実行例として `porter-bench --cond p7 --clients 4 --stalled-clients 1 --bytes 1000 --count 10000` で始まるコマンドを示しています。
- **各案の違い**:
    - 案 A: `--cond` と `--port` だけを指定し、ほかは既定値にします。「同じポート」は 2 回とも既定の 19000、「別のポート」は 2 回目に別の値 (例: 19500) を指定します。
    - 案 B: 案 A に加え、接続・登録の段階だけを早く繰り返すために、`--count` と `--warmup` を小さくします (例: `--count 100 --warmup 10`)。1 回の所要時間が短くなり、同じ時間で多く反復できます。失敗が起きるのは測定の前の接続・登録の段階のため、測定の件数は再現に影響しない見込みですが、確かめていません。
    - 案 C: ユーザーが、過去に失敗したときの条件に近いオプションを指定します。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) `--cond` と `--port` だけを指定し、ほかは既定値にする。
- [ ] B: 案 A に加え、`--count` と `--warmup` を小さくして 1 回を短くする。
- [ ] C: 「その他の回答 / 補足」に指定するオプションを使う。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 11:18:24 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 11:18: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: 過去の失敗の条件に近いと考えられることを優先しました。  
理由: 過去の失敗は、性能測定の連続した実行で起きています。条件の記録がないため、正本文書の実行例と同じ既定値が、最も近いと考えられます。案 B は反復を増やせますが、測定の件数を変えることが再現に影響しないことを確かめていません。

**Related**

[Q-005](#q-005-p7-の失敗への対処の範囲)、[Q-014](#q-014-p7-の反復の回数)

### Q-016 -l ERROR を加える起動の範囲

**Status**

解決済み

**Question**

結合テストの子プロセスの起動のうち、`-l ERROR` を加える範囲を、どこまでにしますか。

**Context**

- **経緯と背景**: [Q-003](#q-003-待ち受けの失敗の診断の範囲) の回答 (A) は、「子プロセスに `-l ERROR` を指定し、待機の失敗時に子プロセスの出力を示す」というものです。どの起動に指定するかは決まっていません。
- **現状** (porter 0ac3525): `porter-test` を子プロセスとして起動する箇所は 85 か所で、すべて `app/porter/test/src/integration/porterSendRecvTest/porterSendRecvTest.cc` にあります。このうち `-l` を指定しているのは 5 か所です (1007 行目の受信側の `-l INFO`、1174、1714、1798、1872 行目の送信側の `-l VERBOSE`)。`"受信待機中"` を待つ箇所は 23 か所で、待つ対象は受信側の子プロセスです。
- 対策元の課題 (BL-023) は、受信側が待ち受けの開始に失敗したときに理由が出ないことです。送信側の起動の失敗は、課題の対象に含まれていません。
- `-l ERROR` を指定すると、エラーのトレースの行が子プロセスの出力に加わります。子プロセスの出力を検査している既存の確認への影響は、確かめていません。影響が見つかった場合は、作業を止めて確認項目を追加します。
- **各案の違い**:
    - 案 A: `"受信待機中"` を待つ対象の受信側の起動のうち、`-l` を指定していないものだけに加えます。課題の対象に限った最小の変更です。
    - 案 B: `-l` を指定していないすべての起動 (80 か所。送信側を含む) に加えます。送信側のエラーのトレースも失敗時に見えますが、既存の確認への影響を確かめる範囲が広がります。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) `"受信待機中"` を待つ対象の受信側の起動だけに加える。
- [ ] B: `-l` を指定していないすべての起動に加える。
- [ ] C: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 11:18:24 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 11:18: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: 課題の対象との一致と、既存の確認への影響の抑制を優先しました。  
理由: 課題は受信側の待ち受けの失敗の診断で、案 A で解決できます。送信側の診断も同時にそろえることを優先する場合は案 B です。

**Related**

[Q-003](#q-003-待ち受けの失敗の診断の範囲)、[Q-004](#q-004-子プロセスの出力を示す処理の置き場所)

### Q-017 分割で設ける共有のヘッダーの名前

**Status**

解決済み

**Question**

テスト ファイルの分割で、複数のスイートが共有する定義を移すヘッダーの名前を、どの形にしますか。

**Context**

- **経緯と背景**: [Q-009](#q-009-複数のスイートを持つファイルの分割) の回答 (A) で、複数のスイートを持つファイルを分割すると決まりました。分割すると、複数のスイートが共有するフィクスチャ、補助関数、型、サブ手順の定義を、同じテスト ディレクトリのヘッダーへ移す必要があります。ヘッダーへ移すこと自体は、サブ手順の入力の規則 (`framework/testfw/docs/test-subprocedures.md` の 33 行目。「対象ディレクトリのテスト ソース、相対パスで取り込む補助ヘッダー」) から決まります。ヘッダーの名前の付け方は、規範に定めがありません。
- **対象**: 分割する 20 本 (porter 5、cplat 14、ルートの app 1) のうち、共有する定義があるディレクトリです。数は着手時に確定します。
- **既存の例**:

    | 例 | 形 |
    | --- | --- |
    | `app/cplat/test/src/libcplatTest/trace/trace_fileTest/traceFileRegistryTest.h` | 共有するフィクスチャのクラス名 (`traceFileRegistryTest`) をファイル名にした形 |
    | `app/porter/test/src/integration/certificateTest/certificate_test_support.h` | snake_case で `_test_support` を付けた形 |
    | `app/cplat/test/src/libcplatTest/win32/serviceApiTest/service_api_fake.h` | snake_case で役割 (`_fake`) を付けた形 |

- **各案の具体例** (`potrSendThreadTest.cc` を 4 本に分割する場合):

    ```text
    案 A: 元のファイル名に Support を付ける
    potrSendThreadTest/potrSendThreadTestSupport.h

    案 B: snake_case で _test_support を付ける (porter の certificateTest の形)
    potrSendThreadTest/potr_send_thread_test_support.h

    案 C: 共有するフィクスチャのクラス名をファイル名にする (cplat の traceFileRegistryTest.h の形)
    potrSendThreadTest/potrSendThreadFixture.h など。フィクスチャを共有しないディレクトリには当てはめられない
    ```

    どの案でも、既存のヘッダー (`traceFileRegistryTest.h` など) は改名せず、そのまま使います。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) `<元のファイル名のベース>Support.h` にする。
- [ ] B: snake_case で `<名前>_test_support.h` にする。
- [ ] C: 共有するフィクスチャのクラス名をファイル名にする。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 11:18:24 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 11:18: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: 20 本で同じ規則を機械的に適用できることと、テスト ファイルの名前 (lowerCamelCase) との統一を優先しました。  
理由: 案 A は、元のファイル名から一意に決まり、フィクスチャを共有しないディレクトリにも当てはめられます。案 B は porter の既存の 1 例と同じ形ですが、テスト ファイルの名前の形と異なります。案 C は、共有する定義がフィクスチャでない場合に名前を決められません。

**Related**

[Q-009](#q-009-複数のスイートを持つファイルの分割)

### Q-018 auth_test の分割後のスイート名

**Status**

解決済み

**Question**

porter の `auth_test.cc` の 4 つのスイートの新しい名前を、どの形にしますか。

**Context**

- **経緯と背景**: [Q-001](#q-001-命名を直す範囲) の Context は、`auth_test` について「ディレクトリ `potrAuthTest`、スイートごとに 1 ファイル」と示していました。ディレクトリ名は、対象ソース (`prod/libsrc/porter/security/potr_auth.c`) から決まります。4 つのスイートとファイルの新しい名前は示していませんでした。
- **現状** (`app/porter/test/src/libporter/auth_test/auth_test.cc`、1828 行):

    | スイート | 定義 | テストの件数 |
    | --- | --- | --- |
    | `auth_test` | `TEST` | 16 |
    | `auth_success_test` | `TEST_P` (193 行目のクラス) | 1 |
    | `auth_rejection_test` | `TEST_P` (330 行目のクラス) | 1 |
    | `auth_transport_test` | `TEST_P` (407 行目のクラス) | 7 |

- **規範**: `how-to-test.md` は、ファイルを分けない場合に「ディレクトリ名と同じ名前のファイル 1 本」と定めています。分けた場合のファイル名に、ディレクトリ名と同じ接頭辞を付けるかどうかは定めていません。規範の例 (`sampleNameTest/` に `sampleFooTest.cc` と `sampleBarTest.cc`) は、対象の関数名から付けています。
- **各案の具体例**:

    ```text
    案 A: 対象ソースの名前 (potrAuth) を接頭辞にする
    potrAuthTest/potrAuthTest.cc            TEST(potrAuthTest, ...)
    potrAuthTest/potrAuthSuccessTest.cc     TEST_P(potrAuthSuccessTest, ...)
    potrAuthTest/potrAuthRejectionTest.cc   TEST_P(potrAuthRejectionTest, ...)
    potrAuthTest/potrAuthTransportTest.cc   TEST_P(potrAuthTransportTest, ...)

    案 B: いまのスイート名を lowerCamelCase にするだけにする
    potrAuthTest/authTest.cc                TEST(authTest, ...)
    potrAuthTest/authSuccessTest.cc         TEST_P(authSuccessTest, ...)
    potrAuthTest/authRejectionTest.cc       TEST_P(authRejectionTest, ...)
    potrAuthTest/authTransportTest.cc       TEST_P(authTransportTest, ...)
    ```

    案 B は、ディレクトリ名と同じ名前のファイルがなくなります。porter の `libporter` のテストのスイート名は、多くが `potr` で始まります (`potrSendThreadTest`、`potrServiceOpenTest` など)。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) `potrAuthTest`、`potrAuthSuccessTest`、`potrAuthRejectionTest`、`potrAuthTransportTest` にする。
- [ ] B: `authTest`、`authSuccessTest`、`authRejectionTest`、`authTransportTest` にする。
- [ ] C: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 11:18:24 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 11:18: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: ディレクトリ名とスイート名の対応と、porter のほかのスイート名との統一を優先しました。  
理由: 案 A は、スイート名からテスト ディレクトリと対象ソースを導けます。案 B は、いまの名前からの変更が小さい一方で、ディレクトリ名との対応が弱くなります。

**Related**

[Q-001](#q-001-命名を直す範囲)、[Q-009](#q-009-複数のスイートを持つファイルの分割)

### Q-019 改名と分割のコミットの分け方

**Status**

解決済み

**Question**

改名と分割を、リポジトリごとに別のコミットに分けますか。

**Context**

- **経緯と背景**: この案件は、4 つのリポジトリ (testfw、porter、cplat、ルート) で、10 ディレクトリの改名と、20 本から 50 本への分割を行います。コミットは統括が行います。コミットの分け方は、どの Q でも決まっていません。
- 改名は、ファイルの移動と、スイート名とサブ手順の名前の置換です。分割は、1 本のファイルの内容を複数のファイルへ移します。同じコミットに入れると、Git が改名を検出しにくくなり、差分のレビューで、名前の置換と内容の移動を見分けにくくなります。分けると、コミットの数が増えます。
- **各案の違い**:
    - 案 A: リポジトリごとに、改名のコミットと分割のコミットを分けます (porter、cplat、ルートで 2 つずつ。porter はこのほかに診断と p7 のコミット)。改名のコミットの時点でも、ビルドとテストが通る状態にします。
    - 案 B: リポジトリごとに、改名と分割を 1 つのコミットにまとめます。
    - 案 C: 分け方を統括に任せ、最終仕様には定めません。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) リポジトリごとに、改名のコミットと分割のコミットを分ける。
- [ ] B: リポジトリごとに、改名と分割を 1 つのコミットにまとめる。
- [ ] C: 最終仕様には定めず、統括がコミットの時点で決める。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 11:18:24 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 11:18: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: 差分のレビューのしやすさと、履歴の追跡 (`git log --follow`) を優先しました。  
理由: 分割するファイルには 3000 行を超えるものがあり、改名と同じコミットに入れると、内容が変わっていないことを差分から確かめにくくなります。コミットの数を抑えることを優先する場合は案 B です。

**Related**

[Q-001](#q-001-命名を直す範囲)、[Q-009](#q-009-複数のスイートを持つファイルの分割)

### Q-020 override-sampleIoTest の名前の扱い

**Status**

解決済み

**Question**

`app/override-sample/test/src/cmd/override-sampleIoTest/` の名前を、どう扱いますか。

**Context**

- **経緯と背景**: [Q-007](#q-007-ハイフンを含むコマンドのテストの名前) の回答 (B) と補足 (「ソース ファイル名+Test であれば問題ない」) で、ハイフンを含むソースのテストは「ソースのファイル名 + `Test`」の規則を明記して改名しないと決まりました。[Q-007](#q-007-ハイフンを含むコマンドのテストの名前) の 19 ディレクトリのうち、次の 1 つは、この形に厳密には合いません。
- **現状**:

    | ディレクトリ | ファイルとスイート | `TEST_SRCS` |
    | --- | --- | --- |
    | `override-sampleTest/` | `override-sampleTest.cc` (`override_sampleTest`、7 件) | なし (`makepart.mk` がない) |
    | `override-sampleIoTest/` | `override-sampleIoTest.cc` (`override_sampleIoTest`、9 件) | `prod/src/cmd/override-sample/override-sample.c` |

    対象ソースは `override-sample.c` の 1 本です。`override-sampleIoTest` は、ソースのファイル名と `Test` の間に `Io` が入っています。`override-sample.c` を `TEST_SRCS` に指定しているテスト ディレクトリは `override-sampleIoTest` だけのため、「ソース 1 本につきテスト ディレクトリは 1 つ」の規則には合っています。
- **各案の違い**:
    - 案 A: 名前を変えず、`how-to-test.md` に、ハイフンを含むソースのテストを同じソースについて複数に分ける場合は、`Test` の前に語を加えてよい、という趣旨を明記します。最終仕様の案は、この形の注記を仮に置いています。
    - 案 B: 名前を変えず、規範にも書きません。明記する規則に厳密には合わないディレクトリが 1 つ残ることを、この案件の残課題一覧に記録します。
    - 案 C: 2 つのディレクトリの役割を調べたうえで、規則に合う形 (例: `TEST_SRCS` を持つ側を `override-sampleTest` にする) へ改名または統合します。内容は、調べた結果を確認項目として追加してから決めます。

**Answer**

選択方式: 単一選択

- [ ] A: 名前を変えず、`Test` の前に語を加えてよいことを `how-to-test.md` に明記する。
- [ ] B: 名前を変えず、規範にも書かず、残課題一覧に記録する。
- [x] C: 規則に合う形へ改名または統合する (内容は追加の確認項目で決める)。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 11:18:24 JST

**Assessment**

選択は C です。2 つのディレクトリの役割を調べたうえで、規則に合う形へ改名または統合します。具体的な形は、調べた結果を Q-021 として確認します。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 11:18: 回答 (C)。解決済み。

**Recommendation**

推奨: なし  
優先した基準: 示せません。  
理由: 2 つのディレクトリを分けている理由 (`override-sampleTest` が `TEST_SRCS` を持たない理由) を確かめておらず、どの形が本来の姿かを判断する根拠が不足しています。変更量の抑制を優先する場合は案 A または案 B、規則と実装の厳密な一致を優先する場合は案 C が整合します。

**Related**

[Q-007](#q-007-ハイフンを含むコマンドのテストの名前)

### Q-021 override-sample のテストを規則に合わせる形

**Status**

解決済み

**Question**

`app/override-sample/test/src/cmd/` の 2 つのテスト ディレクトリ (`override-sampleTest/` と `override-sampleIoTest/`) を、どの形で規則に合わせますか。

**Context**

- **経緯と背景**: [Q-020](#q-020-override-sampleiotest-の名前の扱い) の回答 (C) で、2 つのディレクトリの役割を調べたうえで、規則に合う形へ改名または統合すると決まりました。この Q で具体的な形を決めます。規則は、`framework/testfw/docs/how-to-test.md` の「ソース 1 本につきテスト ディレクトリは 1 つとする」「ディレクトリ名を対象ソースに一致させる」「テスト ファイルとスイート名を一致させる」(1 ファイルに 1 スイート)、および [Q-007](#q-007-ハイフンを含むコマンドのテストの名前) の回答で明記するハイフンを含むソースの規則 (ディレクトリ名とファイル名は「ソースのファイル名 + `Test`」、スイート名はハイフンをアンダースコアに置き換えた名前) です。
- **2 つのディレクトリの役割** (2026-12-06、ルート b22771a6 の作業ツリー):

    | 項目 | `override-sampleTest/` | `override-sampleIoTest/` |
    | --- | --- | --- |
    | ファイル | `makefile` (テンプレート)、`override-sampleTest.cc` (343 行) | `makefile` (テンプレート)、`makepart.mk`、`.gitignore` (`/override-sample.c`)、`override-sampleIoTest.cc` (350 行) |
    | `TEST_SRCS` | なし (`makepart.mk` がない) | `prod/src/cmd/override-sample/override-sample.c` |
    | リンク | 既定だけ | `LIBS += base mock_cplat mock_libc`、`USE_WRAP_MAIN := 1`。Windows は `CPLAT_STATIC` |
    | スイート | `override_sampleTest` (`TEST_F`、7 件) | `override_sampleIoTest` (`TEST`、9 件) |
    | 試験の方法 | ビルド済みのコマンド (`prod/cbin/override-sample`) を `startProcess()` で子プロセスとして起動する黒箱の試験。`LD_LIBRARY_PATH` (Windows は `PATH`) に override-sample、cplat、cjson、zlib、openssl の `prod/lib` を設定し、実ライブラリを使う | 製品の `main` を `__real_main()` として呼ぶ白箱の試験。mock で標準出力の失敗を注入する |
    | 試験の内容 | `--help`、定義ファイルなしの既定動作、定義ファイルによる `liboverride` への差し替え (移譲先が 2 件の場合を含む)、アンロード時の診断ログ (Linux は `libmock_syslog.so` を `LD_PRELOAD`)、長すぎる `TMPDIR` での終了コード 1 | `--help` と通常の経路で、使い方の表示、`fflush()`、`ferror()`、`/dev/full` への出力が失敗したときに `EXIT_FAILURE` を返すこと |
    | サブ手順 | `override_sampleTest.SetUp`、`.TearDown`、`.createConfigFile` | `override_sampleIoTest.disable_console_init` |
    | 追加の経緯 (`git log`) | 2026-02-22 の「テストの構造変更」(a04a0015) 以降 | 2026-11-24 の de529eb3「override-sample の標準出力の失敗の時の終了コードのテストを加える」。ファイルの冒頭のコメントは、先例として `app/struct-meta/test/src/structMetaSampleIoTest/` を挙げています |

- **分かれている理由**: 2 つは、試験の方法とリンクの構成が異なります。`override-sampleTest` は、複数のコンポーネント (コマンド、`libbase`、`liboverride`、cplat など) を実際に動かす結合の試験で、`TEST_SRCS` を持ちません。`override-sampleIoTest` は、`override-sample.c` を対象ソースとし、依存を mock へ差し替える単体の試験です。`override-sampleIoTest` は、既存のディレクトリに加えず、先例 (`structMetaSampleIoTest`) にならって別のディレクトリとして追加されました。
- **規範の関連する記載**: `how-to-test.md` の「`TEST_SRCS` を空にしない」は、`TEST_SRCS` が空でよい例外を、ライブラリ全体を対象とする検査に限っています。同じ文書の「統合テストは `TEST_SRCS` を宣言しない」は、複数のコンポーネントを実際にリンクして検証する統合テストを定めています。`TEST_SRCS` を持たない結合の試験は、porter (`test/src/integration/porterSendRecvTest/` など。`makepart.mk` に「複数コンポーネントの結合確認のため `TEST_SRCS` は指定しない」とコメント)、cplat、process-orchestration-sample、string-catalog-sample では `test/src/integration/` に置かれています。一方、cjson、lua、sqlite、zlib には、`TEST_SRCS` を持たない `test/src/cmd/` のテスト ディレクトリがあります。
- **名前への参照**: 2 つのディレクトリ名とスイート名は、テスト ディレクトリの外 (makefile、CI、正本文書、`.vscode/`) から参照されていません (`git grep` で確認)。`test/src/cmd/` と `test/src/` の makefile は、サブディレクトリを走査するテンプレートです。
- **各案の具体例**:

    ```text
    案 A: 統合する (TEST_SRCS を持つ 1 つのディレクトリにまとめる)
    test/src/cmd/override-sampleTest/
       +- makepart.mk               (override-sampleIoTest/ から移す。TEST_SRCS は override-sample.c)
       +- .gitignore                (override-sampleIoTest/ から移す)
       +- override-sampleTest.cc    TEST_F(override_sampleTest, ...)    7 件 (変更なし)
       +- override-sampleIoTest.cc  TEST(override_sampleIoTest, ...)    9 件 (変更なし)
    test/src/cmd/override-sampleIoTest/ は削除

    案 B: 単体の試験を override-sampleTest に改名し、結合の試験を integration/ へ移す
    test/src/cmd/override-sampleTest/
       +- makepart.mk、.gitignore   (override-sampleIoTest/ から移す)
       +- override-sampleTest.cc    TEST(override_sampleTest, ...)      9 件 (いまの override-sampleIoTest.cc)
    test/src/integration/overrideSampleIntegrationTest/
       +- makepart.mk               (新設。TEST_SRCS を指定しない理由のコメントだけ)
       +- overrideSampleIntegrationTest.cc  TEST_F(overrideSampleIntegrationTest, ...)  7 件 (いまの override-sampleTest.cc)
    test/src/integration/makefile (新設。テンプレート)
    ```

    - 案 A は、ディレクトリ名とソースの対応 (`override-sampleTest` と `override-sample.c`) と、ソース 1 本につきディレクトリ 1 つの規則に合います。テスト ディレクトリは 2 つから 1 つになり、1 つの実行ファイルで 16 件を実行します。ファイル名とスイート名は変わりません。ただし、ハイフンを含むソースのテスト ディレクトリでファイルを分ける場合の名前 (`override-sampleIoTest.cc`) を、`how-to-test.md` の規則に加える必要があります (lowerCamelCase の場合の `sampleFooTest.cc` と同じく、「ソースのファイル名 + 語 + `Test`」を許す趣旨)。また、結合の試験 7 件が、mock_cplat と mock_libc と `libbase` をリンクし、`main` を差し替えた実行ファイルで動くようになります。子プロセスの動作は変わりませんが、テストの実行体が読み込む `libbase` が起動時に定義ファイルを読むこと (`override-sampleIoTest.cc` の冒頭のコメント) との干渉がないことを、着手時に確かめます。
    - 案 B は、単体の試験と結合の試験を、規範と他の app の配置 (`integration/`) に合わせて分けます。変更は、スイート名 2 つ (`override_sampleIoTest` を `override_sampleTest`、`override_sampleTest` を `overrideSampleIntegrationTest`) とサブ手順の名前 4 つ、ディレクトリ 1 つと makefile 1 つの新設です。結合のテストの名前は、cplat (`hashtableIntegrationTest` など) と string-catalog-sample (`catalogIntegrationTest`) の `<対象>IntegrationTest` の形にならった例で、規範に定めはありません。別の名前にする場合は D に記入してください。
    - どちらの案も、テストの件数 (合計 16 件) と、テストの本体は変わりません。`override-sample.c` のカバレッジの帰属先は 1 つのままです。
    - 同じ形 (コマンドのソースのテストに `Io` を挟んだ名前) の `app/struct-meta/test/src/structMetaSampleIoTest/` の扱いは、[Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) で確認します。

**Answer**

選択方式: 単一選択

- [ ] A: 統合し、`override-sampleTest/` に `override-sampleTest.cc` と `override-sampleIoTest.cc` を置く。ハイフンを含むソースのテストでファイルを分ける場合の名前の規則を `how-to-test.md` に加える。
- [x] B: (推奨) 単体の試験を `override-sampleTest/override-sampleTest.cc` (スイート `override_sampleTest`) にし、結合の試験を `integration/overrideSampleIntegrationTest/overrideSampleIntegrationTest.cc` (スイート `overrideSampleIntegrationTest`) へ移す。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 13:07:25 JST

**Assessment**

選択は B (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 13:07: 回答 (B)。解決済み。

**Recommendation**

推奨: B  
優先した基準: 規範が定める単体テストと統合テストの区別 (`TEST_SRCS` の有無) に、ディレクトリの配置を合わせることを優先しました。  
理由: `override-sampleTest.cc` は、複数のコンポーネントを実際に動かす結合の試験で、規範の「統合テストは `TEST_SRCS` を宣言しない」に当たります。いまは `TEST_SRCS` を持たないまま `cmd/` に置かれており、「`TEST_SRCS` を空にしない」の例外 (ライブラリ全体の検査) にも当たりません。案 B は、結合の試験を他の app と同じ `integration/` へ移し、`cmd/` には対象ソースに対応する単体のテスト 1 つだけを残すため、どの規則にも例外を加えずに済みます。変更量と規則の追記を避けることを優先する場合は、ディレクトリが 1 つで済む案 A です。ただし案 A は、ハイフンを含むソースの規則への追記が要ります。

**Related**

[Q-007](#q-007-ハイフンを含むコマンドのテストの名前)、[Q-020](#q-020-override-sampleiotest-の名前の扱い)、[Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い)

### Q-022 ディレクトリ名と対象ソースの対応の不適合の扱い

**Status**

解決済み

**Question**

テスト ディレクトリ名が対象ソースのファイル名と対応しないテストと、1 本のソースを複数のテスト ディレクトリが対象にしているテストを、この案件でどこまで直しますか。

**Context**

- **経緯と背景**: 最終仕様の受入条件 AC-02 は、「全件の走査を再実行し、規則に合わないディレクトリ名、ファイル名、スイート名、および複数のスイートを持つファイルが 0 件」としています。これまでの走査 ([Q-001](#q-001-命名を直す範囲) から [Q-010](#q-010-例示用のテストの名前) の時点) が対象にしたのは、名前の文字の形 (`_` やハイフン、先頭の大文字、末尾の `Test`) と、1 ファイルに 1 スイートの規則でした。[Q-021](#q-021-override-sample-のテストを規則に合わせる形) の調査で、`override-sampleIoTest` と同じ形のテストがほかにもあることが分かったため、ディレクトリ名と `TEST_SRCS` の対応を全件で走査しました。
- **走査の方法**: 2026-12-06 の作業ツリー (ルート b22771a6) で、`app/*/test/src/` の `.cc` を含むディレクトリの `makepart.mk` と `makelocal.mk` から `TEST_SRCS` を読み、ソースのファイル名から規則どおりに導いた名前 (lowerCamelCase 化して `Test`。ハイフンを含む場合はそのまま `Test`) とディレクトリ名を比べました。スクリプトによる機械的な比較のため、件数は目安です。この案件ですでに改名するディレクトリ (改名の表の R-01 から R-18) と、[Q-020](#q-020-override-sampleiotest-の名前の扱い)、[Q-021](#q-021-override-sample-のテストを規則に合わせる形) の 2 つは、除いています。
- **走査の結果**:

    | 種類 | 件数 | 例 |
    | --- | --- | --- |
    | `TEST_SRCS` が 1 本で、ディレクトリ名がソースのファイル名と対応しない | 35 ディレクトリ (struct-meta 13、porter 7、cplat 6、calc 4、string-catalog-sample 2、cjson 1、openssl 1、zlib 1) | struct-meta の `structMetaSampleIoTest` (`struct_meta_sample.c`)、`jsonDecodeTest` (`decode.c`)、`structMetaIndexTest` (`index.c`)。porter の `cmd/porterConfigCheckTest` (`porter-config-check.c`。ハイフンを含むソースを lowerCamelCase 化した名前)。calc の `libcalcbaseTest/addTest` (`calcbase_add.c`) |
    | `TEST_SRCS` が 2 本以上 | 28 ディレクトリ (cplat 18 など) | cplat の `net/socketTest` (`socket_linux.c`、`socket_windows.c` など 4 本)、`hashtable/hashtableTest` (8 本) |
    | 1 本のソースを、複数のテスト ディレクトリが `TEST_SRCS` に指定している | 12 本のソース (cplat 5、porter 5、string-catalog-sample 1、struct-meta 1) | porter の `porter-test.c` (`cmd/porterTestOutputTest` と `cmd/porterTestOutputTracerTest`)、struct-meta の `index.c` (`structMetaIndexTest` と `structMetaIndexFailureTest`) |

- **規則を当てはめにくい形**: `TEST_SRCS` が 2 本以上のディレクトリの多くは、OS ごとに分けたソース (`socket_linux.c` と `socket_windows.c` など) を 1 つのテストで試験しています。いまの規範は、この場合のディレクトリ名を定めていません。直す場合は、規則の追加から検討が要ります。
- **各案の違い**:
    - 案 A: この案件では直さず、3 種類の不適合を、この案件の残課題一覧へ記録します。AC-02 の走査の判定の範囲を、名前の文字の形と 1 ファイルに 1 スイートの規則に限ると、最終仕様に明記します。`structMetaSampleIoTest` は、`override-sampleIoTest` と同じ形のまま残ります。
    - 案 B: 案 A に加え、`override-sampleIoTest` と同じ形で、対象ソースに対応するテスト ディレクトリがほかにない `structMetaSampleIoTest` 1 つだけを、`structMetaSampleTest` (ファイルとスイートも同名) に改名します。残りは残課題一覧へ記録します。
    - 案 C: 3 種類の不適合を、すべてこの案件で直します。OS ごとに分けたソースの規則の追加、約 60 のディレクトリの改名または統合、porter と cplat と struct-meta などの書き込み先の追加、並行する案件とのコミットの順序の再調整が要ります。改名の一覧は、最終仕様の案で示します。

**Answer**

選択方式: 単一選択

- [ ] A: (推奨) この案件では直さず、残課題一覧へ記録する。AC-02 の判定の範囲を明記する。
- [ ] B: `structMetaSampleIoTest` だけを `structMetaSampleTest` に改名し、残りは残課題一覧へ記録する。
- [x] C: 3 種類の不適合を、すべてこの案件で直す。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 13:07:25 JST

**Assessment**

選択は C です。推奨と異なり、3 種類の不適合 (ディレクトリ名と対象ソースの不対応、TEST_SRCS が 2 本以上、1 本のソースを複数のディレクトリが対象にする) をすべてこの案件で直します。範囲が広がるため、規範で名前を一意に決められない形 (OS ごとに分けたソースなど) の扱いは、追加の Q で確認します。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 13:07: 回答 (C)。解決済み。

**Recommendation**

推奨: A  
優先した基準: 規則を当てはめられない形を、規則の検討なしに直さないことと、この案件の対象 (命名の文字の形と診断) を保つことを優先しました。  
理由: 3 種類の不適合のうち、`TEST_SRCS` が 2 本以上の 28 ディレクトリは、いまの規範ではディレクトリ名を一意に決められず、規則の追加から検討が要ります。複数のディレクトリが同じソースを対象にしている 12 本も、統合するかソースを分けるかの判断がソースごとに要ります。この案件で扱うと、合意済みの範囲 (改名 10 ディレクトリ、分割 20 本) を大きく超えます。`override-sampleIoTest` と同じ形を残さないことを優先する場合は、変更が 1 ディレクトリで済む案 B です。

**Related**

[Q-001](#q-001-命名を直す範囲)、[Q-020](#q-020-override-sampleiotest-の名前の扱い)、[Q-021](#q-021-override-sample-のテストを規則に合わせる形)

### Q-023 staticAccessTest の規則との違いの書き方

**Status**

解決済み

**Question**

[Q-012](#q-012-static-access-の新しい名前) の回答で決めた `staticAccessTest` は、規範の「対象ソースが担う代表的な関数名や機能名をディレクトリ名にしません」に合いません。このことを、`how-to-test.md` に書きますか。

**Context**

- **経緯と背景**: [Q-012](#q-012-static-access-の新しい名前) の回答 (B) で、`app/tutorial/test/src/static-access/` を `staticAccessTest/staticAccessTest.cc` (スイート `staticAccessTest`) に改めると決まりました。対象ソースは `sample-static-lib/samplestatic.c` で、規範の文面どおりの名前は `samplestaticTest` です。[Q-012](#q-012-static-access-の新しい名前) の Context は、案 B を「例示用のテストの例外として扱うことになります」としていました。例外をどこに書くかは決まっていません。
- **規範の該当箇所**: `framework/testfw/docs/how-to-test.md` の「ディレクトリ名を対象ソースに一致させる」(88〜91 行目) が規則を定め、同じ文書の「ファイル内に閉じた関数は inject で到達させる」(161 行目) が、静的関数のテストの置き場所の例として、このディレクトリの名前を挙げています。[Q-010](#q-010-例示用のテストの名前) の回答 (A) で、161 行目の例は新しい名前に更新すると決まっています。更新すると、規則の節の 70 行ほど後に、規則と異なる名前が例として現れます。
- **各案の具体例**:

    ```text
    案 A: how-to-test.md には書かない
    161 行目: 静的関数を扱うテストは、app/tutorial/test/src/staticAccessTest/ のように専用ディレクトリへ配置します。
    例外は、この案件の最終仕様の AC-02 の判定だけで扱う

    案 B: how-to-test.md の 161 行目の後に、例外であることを書く (趣旨)
    この例はチュートリアルの主題を名前で示すため、対象ソース (samplestatic.c) ではなく
    機能の名前を使っています。通常のテストは「ディレクトリ名を対象ソースに一致させる」に従います。
    ```

    - 案 A は、規範の文面を変えません。読み手が 161 行目の例から名前の付け方をまねると、規則と異なる名前のテストが作られるおそれがあります。
    - 案 B は、規範の中で規則と例の関係が閉じます。規範に、特定の例のための記載が 1 つ加わります。

**Answer**

選択方式: 単一選択

- [ ] A: `how-to-test.md` には書かず、最終仕様の AC-02 の判定だけで例外として扱う。
- [ ] B: (推奨) `how-to-test.md` の 161 行目の後に、この例が規則の例外であることを書く。
- [x] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足: app/tutorial/test/src/static-access/ を規範に合わせることを優先したい。

回答者: Tetsuo Honda  
回答日時: 2026-12-06 13:07:25 JST

**Assessment**

選択は D です。補足は「app/tutorial/test/src/static-access/ を規範に合わせることを優先したい。」です。規則の例外を設けず、規範の「ディレクトリ名を対象ソースに一致させる」に従い、対象ソース `samplestatic.c` から `samplestaticTest/samplestaticTest.cc` (スイート `samplestaticTest`) とします。Q-012 の回答 (B、`staticAccessTest`) は、この回答で置き換えます。`how-to-test.md` の 161 行目の例も、この名前に改めます。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 13:07: 回答 (D)。解決済み。

**Recommendation**

推奨: B  
優先した基準: 正本の中で、規則と例が食い違わないことを優先しました。  
理由: 161 行目は、テストの置き場所の例として名前を示しており、読み手がそのまま名前の付け方の見本にするおそれがあります。案 B は、例外であることを同じ文書で示すため、規則の読み違いを防げます。規範の記載を増やさないことを優先する場合は案 A です。

**Related**

[Q-010](#q-010-例示用のテストの名前)、[Q-012](#q-012-static-access-の新しい名前)

### Q-024 複数のファイルを持つディレクトリの改名でのファイル名

**Status**

解決済み

**Question**

テスト ファイルを複数持つテスト ディレクトリを、規則に合わせて改名するとき、ディレクトリの中のファイル名とスイート名も変えますか。

**Context**

- **経緯と背景**: [Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) の回答 (C) で、ディレクトリ名が対象ソースのファイル名と対応しないテストを、すべてこの案件で直すと決まりました。ファイルが 1 本だけのディレクトリは、規範の「ファイルを分ける必要がない場合は、ディレクトリ名と同じ名前のファイル 1 本にします」から、ファイル名とスイート名もディレクトリ名に合わせると一意に決まります。ファイルが複数のディレクトリについては、規範は「ファイル名とスイート名を一致させ、1 ファイルに 1 スイート」とだけ定め、ファイル名を「テスト対象の関数ごと」に付けることを認めています。ディレクトリ名との関係は定めていません。
- **該当するディレクトリ** (2026-12-06、ルート 176bec13、cplat 79ea83bb の作業ツリー):

    | ディレクトリ | 対象ソース | 規則どおりの名前 | ファイル (スイートの件数) |
    | --- | --- | --- | --- |
    | cplat の `test/src/libcplatTest/trace/traceTest/` | `trace/tracer.c` | `tracerTest/` | `traceTest.cc` (58。分割 S-17 で `traceResidualTest.cc` (1) を分ける)、`traceAllocFailureTest.cc` (4)、`traceCoverageTest.cc` (19)、`traceHookTest.cc` (15)、`traceShutdownTest.cc` (1) |
    | cjson の `test/src/cmd/cjsonTest/` | `jsonc/cJSON_JSONC.c` | [Q-030](#q-030-大文字の続くソース名の-lowercamelcase-化) の回答で決まる (例: `cjsonJsoncTest/`) | `cjsonTest.cc` (3)、`cjsonJsoncTest.cc` (9) |

    このほか、[Q-026](#q-026-主たる対象が名前から決まるディレクトリの残りのソース)、[Q-027](#q-027-主たる対象が名前から決まらないディレクトリの扱い)、[Q-029](#q-029-同じソースを対象にしリンクの構成が異なるディレクトリ) の回答で、ディレクトリを統合する場合や、テストを別のディレクトリへ移す場合にも、移したファイルの名前に同じ判断が要ります。

- **各案の具体例** (cplat の `traceTest/` の場合):

    ```text
    案 A: ファイル名とスイート名を変えない
    trace/tracerTest/
       +- traceTest.cc              TEST_F(traceTest, ...)
       +- traceResidualTest.cc      TEST(traceResidualTest, ...)
       +- traceAllocFailureTest.cc  TEST_F(traceAllocFailureTest, ...)
       +- traceCoverageTest.cc、traceHookTest.cc、traceShutdownTest.cc (変更なし)

    案 B: 変更前のディレクトリと同じ名前のファイルだけを、新しいディレクトリ名に改める
    trace/tracerTest/
       +- tracerTest.cc             TEST_F(tracerTest, ...)   (いまの traceTest.cc)
       +- traceResidualTest.cc、traceAllocFailureTest.cc など (変更なし)

    案 C: すべてのファイルの接頭辞を新しいディレクトリ名に合わせる
    trace/tracerTest/
       +- tracerTest.cc、tracerResidualTest.cc、tracerAllocFailureTest.cc、
          tracerCoverageTest.cc、tracerHookTest.cc、tracerShutdownTest.cc
    ```

    - 案 A は、規範の文面に合い、変更はディレクトリの移動だけです。ディレクトリ名と同じ名前のファイルがなくなります。
    - 案 B は、主たるファイルをディレクトリ名から見つけられます。cjson の場合は、新しいディレクトリ名 (例: `cjsonJsoncTest`) と同じ名前のファイル `cjsonJsoncTest.cc` がすでにあるため、`cjsonTest.cc` をどう扱うかが別に要ります。
    - 案 C は、名前がそろいます。変更するスイート名とサブ手順の名前が最も多くなります。

**Answer**

選択方式: 単一選択

- [ ] A: (推奨) ファイル名とスイート名を変えず、ディレクトリだけを改名する。
- [ ] B: 変更前のディレクトリと同じ名前のファイルだけを、新しいディレクトリ名に改める。
- [x] C: すべてのファイルの接頭辞を、新しいディレクトリ名に合わせる。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 13:40:47 JST

**Assessment**

選択は C です。推奨と異なり、複数のファイルを持つディレクトリを改名する場合は、すべてのファイルの接頭辞とスイート名を新しいディレクトリ名に合わせます。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 13:40: 回答 (C)。解決済み。

**Recommendation**

推奨: A  
優先した基準: 規範の文面に合う範囲で、変更量と名前の衝突を抑えることを優先しました。  
理由: 規範は、複数のファイルを持つディレクトリのファイル名を、テスト対象の関数ごとに付けることを認めており、案 A のままで規則に合います。`traceXxxTest` は cplat のトレースの API (`cplat_trace_*`) に対応する名前です。案 B は cjson で名前が衝突します。ディレクトリ名とファイル名の対応を優先する場合は案 B または案 C です。

**Related**

[Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い)、[Q-030](#q-030-大文字の続くソース名の-lowercamelcase-化)

### Q-025 OS ごとに分けたソースのテストの名前と形

**Status**

解決済み

**Question**

OS ごとに分けたソース (`socket_linux.c` と `socket_windows.c` など) を対象にするテストを、どの名前と形で規則に合わせますか。

**Context**

- **経緯と背景**: [Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) の回答 (C) で、`TEST_SRCS` が 2 本以上のテストと、ディレクトリ名が対象ソースと対応しないテストを、この案件で直すと決まりました。規範 (`framework/testfw/docs/how-to-test.md`) は、ディレクトリ名を「対象ソースのファイル名を lowerCamelCase 化して `Test` を付けた名前」とし、`TEST_SRCS` に対象ソースを 1 本だけ指定すると定めています。OS ごとに分けたソースの扱いは定めていません。
- **ソースの事実**: cplat の OS ごとのソースは、ファイル全体を `#if defined(PLATFORM_LINUX)` または `#if defined(PLATFORM_WINDOWS)` で囲んでいます (例: `net/socket_linux.c` の 11 行目、`crt/temp_dir_windows.c` の 20 行目)。1 回のビルドで中身がコンパイルされるのは、組のうち 1 本だけです。
- **該当するディレクトリ** (cplat の `test/src/libcplatTest/` 配下、10 ディレクトリ):

    | ディレクトリ | `TEST_SRCS` | テスト ファイル |
    | --- | --- | --- |
    | `runtime/processPriorityTest/` | `process_priority_linux.c`、`process_priority_windows.c` | `processPriorityLinuxTest.cc` (18)、`processPriorityWindowsTest.cc` (9) |
    | `crypto/cryptoTest/` | `crypto_linux.c`、`crypto_windows.c` | 3 本 (38) |
    | `crypto/randomTest/` | `random_linux.c`、`random_windows.c` | 1 本 (6) |
    | `mmap/mmapTest/` | `mmap_linux.c`、`mmap_windows.c` | 2 本 (22) |
    | `sync/syncTest/` | `sync_linux.c`、`sync_windows.c` | 10 本 (97) |
    | `net/socketTest/` | `socket_linux.c`、`socket_windows.c`、`socket_watch_linux.c`、`socket_watch_windows.c` | `socketTest.cc` (7600 行、86) |
    | `net/endpointTest/` | `endpoint.c`、`endpoint_linux.c`、`endpoint_windows.c` | `endpointTest.cc` (分割 S-11 の後は 2 本) |
    | `runtime/stackLimitTest/` | `stack_limit_linux.c` だけ (Windows の組はない) | 1 本 (8) |
    | `crt/tempDirTest/` | `temp_dir_windows.c` だけ (Linux の組はない) | 1 本 (10) |
    | `crt/tempFileTest/` | `temp_file_windows.c` だけ (Linux の組はない) | 1 本 (15) |

    `localTimeTest/` の `clock_local_rules_linux.c` と `clock_local_rules_windows.c` を新しいディレクトリへ分ける場合 ([Q-026](#q-026-主たる対象が名前から決まるディレクトリの残りのソース)) の名前も、この回答に従います。porter の `integration/porterCancelFailureTest/` も cplat のソケットの 4 本を `TEST_SRCS` に持ちますが、目的が異なるため [Q-028](#q-028-カバレッジ以外の目的で-test_srcs-を使うテスト) で扱います。

- **各案の具体例**:

    ```text
    案 A: OS の接尾辞 (_linux、_windows) を除いた名前を「対象ソースのファイル名」とみなす規則を加える
    net/socketTest/        TEST_SRCS = socket_linux.c socket_windows.c           (名前は変わらない)
    net/socketWatchTest/   TEST_SRCS = socket_watch_linux.c socket_watch_windows.c (新設。socketTest.cc から該当のテストを移す)
    runtime/stackLimitTest/、crt/tempDirTest/、crt/tempFileTest/、cryptoTest/ など (名前は変わらない)

    案 B: 規則をそのまま当てはめ、OS ごとのソースごとにディレクトリを分ける
    net/socketLinuxTest/         TEST_SRCS = socket_linux.c          SKIP_BUILD = WINDOWS
    net/socketWindowsTest/       TEST_SRCS = socket_windows.c        SKIP_BUILD = LINUX
    net/socketWatchLinuxTest/、net/socketWatchWindowsTest/ (同様)
    runtime/stackLimitLinuxTest/、crt/tempDirWindowsTest/、crt/tempFileWindowsTest/ (改名)
    ```

    - 案 A は、`how-to-test.md` に OS の組の規則を加えます。名前が変わるのは、2 つの語幹 (`socket` と `socket_watch`) を持つ `socketTest` を分けるところだけです。両方の OS で同じ API を試験するテストは、1 つのディレクトリに残ります。
    - 案 B は、規則に語を加えません。7 つのディレクトリが約 15 に増え、両方の OS で動くテスト (API の契約の確認など) は、両方のディレクトリに同じ内容を置くか、どちらかに寄せる判断が要ります。`#if` で OS を分けているテストの本体は、ディレクトリごとに分け直します。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) OS の接尾辞を除いた名前をディレクトリ名とし、同じ語幹の OS ごとのソース (と共通のソース) を 1 つのディレクトリの `TEST_SRCS` に並べる規則を `how-to-test.md` に加える。`socketTest` は `socketTest` と `socketWatchTest` に分ける。
- [ ] B: OS ごとのソースごとにディレクトリを分ける (`socketLinuxTest` など)。片方の OS だけのソースは、接尾辞を含めた名前に改名する。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 13:40:47 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 13:40: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: 規範の「ソース 1 本につきテスト ディレクトリ 1 つ」の目的 (カバレッジの重複計上を防ぐこと) との一致と、同じ API の試験を OS ごとに重複させないことを優先しました。  
理由: OS ごとのソースは、1 回のビルドで 1 本だけがコンパイルされるため、案 A でも重複計上は起きません。cplat の公開 API は OS によらず同じ契約で、試験も 1 か所にまとまっているほうが保守しやすくなります。規則に語を加えないことを優先する場合は案 B です。

**Related**

[Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い)、[Q-026](#q-026-主たる対象が名前から決まるディレクトリの残りのソース)、[Q-028](#q-028-カバレッジ以外の目的で-test_srcs-を使うテスト)

### Q-026 主たる対象が名前から決まるディレクトリの残りのソース

**Status**

解決済み

**Question**

`TEST_SRCS` が 2 本以上で、そのうち 1 本がディレクトリ名に対応するテストについて、残りのソースをどう扱いますか。

**Context**

- **経緯と背景**: [Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) の回答 (C) で、`TEST_SRCS` が 2 本以上のテストも直すと決まりました。規範は `TEST_SRCS` を対象ソース 1 本とし、リンクを成立させる依存は `ADD_SRCS` に指定すると定めています。ディレクトリ名に対応するソースが `TEST_SRCS` にあるため、残すソース (主たる対象) は規則から決まります。残りのソースの扱いは、規則から一意に決まりません。
- **`ADD_SRCS` の性質**: `framework/makefw/docs/makeparts.md` の「TEST_SRCS と ADD_SRCS の選択基準」のとおり、`ADD_SRCS` は通常のフラグでコンパイルされ、override ヘッダーによる関数の置換 (mock への差し替え) の対象になりません。カバレッジの集計の対象にもなりません。残りのソースの中の分岐を mock で操作しているテストは、`ADD_SRCS` へ移すだけでは失敗するか、その分岐へ到達できなくなります。
- **該当するディレクトリ** (9 ディレクトリ):

    | ディレクトリ | 主たる対象 | 残りのソース (そのソースを `TEST_SRCS` に持つ別のディレクトリ) |
    | --- | --- | --- |
    | cplat `clock/localTimeTest/` | `local_time.c` | `clock_local_rules_linux.c`、`clock_local_rules_windows.c` (なし)、`calendar.c` (`calendarTest`)、`utc_time.c` (`utcTimeTest`)、`timespan.c` (`timespanTest`) |
    | cplat `clock/utcTimeTest/` | `utc_time.c` | `calendar.c` (`calendarTest`) |
    | cplat `crt/sysStatTest/` | `sys_stat.c` | `sys_stat_format.c` (`sysStatFormatTest`) |
    | cplat `runtime/symLoaderInitTest/` | `sym_loader_init.c` | `sym_loader_dispose.c` (`symLoaderDisposeTest`) |
    | cplat `runtime/symLoaderResolveTest/` | `sym_loader_resolve.c` | `sym_loader_dispose.c` (`symLoaderDisposeTest`) |
    | cplat `locale/uiLanguageTest/` | `ui_language.c` | `ui_language_tag.c` (なし。分割 S-10 で `uiLanguageTagTest` スイートを別のファイルにする) |
    | cplat `service/serviceLinuxTest/` | `service_linux.c` | `service_linux_events.c` (なし) |
    | service-sample `cmd/service-sampleTest/` | `service-sample.c` | `service-sample-impl.c` (なし) |
    | string-catalog-sample `cmd/sampleMessagesTest/` | `gen/sample_messages.c` | `gen/sample_metrics.c`、`gen/sample_trace.c` (なし) |

    「別のディレクトリ」があるソースは 5 本 (`calendar.c`、`utc_time.c`、`timespan.c`、`sys_stat_format.c`、`sym_loader_dispose.c`) で、[Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) の「1 本のソースを複数のディレクトリが対象にする」12 本のうち 5 本は、ここを直すと解消します。ないソースは 7 本です。

- **各案の具体例** (`uiLanguageTest` の場合):

    ```text
    案 A: 残りのソースを TEST_SRCS から外し、自分のディレクトリがないソースはディレクトリを新設する
    locale/uiLanguageTest/      TEST_SRCS = ui_language.c       ADD_SRCS += ui_language_tag.c
       +- uiLanguageTest.cc
    locale/uiLanguageTagTest/   TEST_SRCS = ui_language_tag.c   (新設。uiLanguageTagTest.cc を移す)

    案 B: 自分のディレクトリがあるソースだけを ADD_SRCS へ移し、ないソースは TEST_SRCS に残すことを例外として認める
    locale/uiLanguageTest/      TEST_SRCS = ui_language.c ui_language_tag.c   (変更なし)
    clock/utcTimeTest/          TEST_SRCS = utc_time.c    ADD_SRCS += calendar.c

    案 C: 残りのソースをすべて ADD_SRCS へ移し、ディレクトリは新設しない
    locale/uiLanguageTest/      TEST_SRCS = ui_language.c       ADD_SRCS += ui_language_tag.c
    (ui_language_tag.c はどのディレクトリの TEST_SRCS にもなくなる)
    ```

    - 案 A は、例外を設けずに規則に合います。新設は 7 本のソースのディレクトリ (OS ごとの 2 本の名前は [Q-025](#q-025-os-ごとに分けたソースのテストの名前と形) の回答に従う) で、そのソースを主に試験するテストを移します。`ADD_SRCS` へ移したことで失敗するテストは、そのソースのディレクトリへ移します。
    - 案 B は、重複して対象にしている 5 本だけを直します。7 本のソースは、`TEST_SRCS` が 2 本以上のまま、規範に例外として残ります。
    - 案 C は、ディレクトリを新設しません。7 本のソースは、カバレッジの集計から外れます。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) 残りのソースを `TEST_SRCS` から外す。自分のディレクトリがあるソースは `ADD_SRCS` へ移し、ないソースはディレクトリを新設してテストを移す。
- [ ] B: 自分のディレクトリがあるソースだけを `ADD_SRCS` へ移し、ないソースは `TEST_SRCS` に残すことを例外として認める。
- [ ] C: 残りのソースをすべて `ADD_SRCS` へ移し、ディレクトリは新設しない。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 13:40:47 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 13:40: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: 例外を設けずに規範に合わせること ([Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) の回答 C と [Q-023](#q-023-staticaccesstest-の規則との違いの書き方) の補足の方針) と、カバレッジの帰属先を失わないことを優先しました。  
理由: 案 C は 7 本のソースがカバレッジの集計から外れ、案 B は規範に例外が残ります。変更量を抑えることを優先する場合は案 B です。

**Related**

[Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い)、[Q-024](#q-024-複数のファイルを持つディレクトリの改名でのファイル名)、[Q-025](#q-025-os-ごとに分けたソースのテストの名前と形)

### Q-027 主たる対象が名前から決まらないディレクトリの扱い

**Status**

解決済み

**Question**

`TEST_SRCS` が 2 本以上で、どのソースもディレクトリ名に対応しないテストを、どの形で規則に合わせますか。

**Context**

- **経緯と背景**: [Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) の回答 (C) で直すと決まったテストのうち、次の 8 ディレクトリは、ディレクトリ名がどのソースにも対応せず、残すソースを規則から決められません。多くは、1 つの機能を構成する複数のソースを、機能の単位で試験しています。
- **該当するディレクトリ**:

    | ディレクトリ | `TEST_SRCS` | テスト ファイル (件数) |
    | --- | --- | --- |
    | cplat `hashtable/hashtableTest/` | `hashtable_layout.c`、`_key.c`、`_arena.c`、`_create.c`、`_validate.c`、`_modify.c`、`_query.c`、`_grow.c` (8 本) | 17 本 (175) |
    | cplat `string_catalog/stringCatalogFilterSlotTest/` | `filter_slot.c`、`filter_describe.c`、`filter_source.c` | 10 本 (分割 S-16 の後は 11 本) |
    | cplat `string_catalog/stringCatalogFilterImageTest/` | `filter_compile.c`、`filter_image.c` | 6 本 (45) |
    | cplat `benchIoFailureTest/` | `cmd/bench-io/bench_stdio.c`、`bench_mmap.c` | 1 本 (3) |
    | porter `libporter/packetEmissionTest/` | `potr_send_thread.c`、`potr_health_thread.c`、`thread_recv_window.c`、`potr_recv_thread.c`、`potr_tcp_control.c` (うち 4 本は、自分のディレクトリでも `TEST_SRCS`)。4 本の `.inject.c` を使う | 1 本 (10) |
    | string-catalog-sample `cmd/sampleFilterTest/` | `sample_filter_file.c`、`sample_filter_share.c`、`sample_filter_share_region.c`、`sample_filter_warning.c`、`sample_worker_context.c`、`gen/sample_worker_trace.c` | 5 本 (28) |
    | string-catalog-sample `cmd/sampleFilterShareClockTest/` | `sample_filter_share_region.c` (`sampleFilterTest` と重複) | 1 本 (1) |
    | struct-meta `structMetaAccessTest/` | `access/access.c`、`access/path.c` | 1 本 (10) |

- **各案の具体例** (`hashtableTest` と `packetEmissionTest` の場合):

    ```text
    案 A: ソースごとにディレクトリを分け、各テストを、主に試験するソースのディレクトリへ振り分ける
    hashtable/hashtableLayoutTest/  TEST_SRCS = hashtable_layout.c   ADD_SRCS = ほかの hashtable_*.c
    hashtable/hashtableKeyTest/、hashtableArenaTest/、... hashtableGrowTest/ (8 ディレクトリ)
    libporter/packetEmissionTest/ のテストは、potrSendThreadTest/ などの既存のディレクトリへ移し、
    potr_tcp_control.c は potrTcpControlTest/ を新設する

    案 B: 機能の単位のテストとして、1 つのディレクトリに複数のソースを置くことを規則に加える
    hashtable/hashtableTest/  TEST_SRCS = hashtable_*.c の 8 本   (名前は共通の接頭辞から導く。変更なし)
    string_catalog/filterTest/  (いまの stringCatalogFilterSlotTest と stringCatalogFilterImageTest。
                                 filter_*.c の 5 本を 1 つにまとめる)
    ほかのディレクトリと TEST_SRCS が重なるソース (packetEmissionTest の 4 本など) は ADD_SRCS へ移す
    ```

    - 案 A は、規範に語を加えません。テストを、どのソースの分岐を確かめているかで振り分ける作業が、ディレクトリごとに要ります (`hashtableTest` は 175 件)。複数のソースの `static` 関数を同時に使うテスト (`packetEmissionTest` は 4 本の `.inject.c` を使う) は、振り分けられない場合があります。その場合の扱いは、作業の前に追加の確認項目で確かめます。
    - 案 B は、`how-to-test.md` に「機能の単位のテスト」の規則 (名前は共通の接頭辞、ほかのディレクトリと `TEST_SRCS` を重ねない) を加えます。名前の変更とディレクトリの統合で済み、テストの振り分けは要りません。規範の「ソース 1 本に対してテスト 1 本」の設計の例外になります。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) ソースごとにディレクトリを分け、テストを主に試験するソースのディレクトリへ振り分ける。
- [ ] B: 機能の単位のテストとして、1 つのディレクトリに複数のソースを置く規則を `how-to-test.md` に加え、名前とディレクトリの重なりだけを直す。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 13:40:47 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 13:40: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: 例外を設けずに規範に合わせること ([Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) の回答 C と [Q-023](#q-023-staticaccesstest-の規則との違いの書き方) の補足の方針) を優先しました。  
理由: 規範は、ソース 1 本ごとに `static` 関数を含む全分岐へ到達する設計を定めており、案 A はその設計に合います。ただし作業量は、この案件の中で最も大きくなります。変更量を抑えることや、機能の単位での試験の読みやすさを優先する場合は案 B です。

**Related**

[Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い)、[Q-024](#q-024-複数のファイルを持つディレクトリの改名でのファイル名)、[Q-026](#q-026-主たる対象が名前から決まるディレクトリの残りのソース)

### Q-028 カバレッジ以外の目的で TEST_SRCS を使うテスト

**Status**

解決済み

**Question**

製品ソースのカバレッジではなく、override ヘッダーによる置換を効かせるために `TEST_SRCS` を使っているテストを、どう扱いますか。

**Context**

- **経緯と背景**: [Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) の回答 (C) で直すと決まったテストのうち、次の 6 ディレクトリは、`TEST_SRCS` を、製品ソースのカバレッジのためではなく、override ヘッダーによる関数の置換を効かせるために使っています。`TEST_SRCS` だけが置換の対象になり、`ADD_SRCS` とテスト ディレクトリ直下のソースは対象にならないためです (`framework/makefw/docs/makeparts.md` の「TEST_SRCS と ADD_SRCS の選択基準」)。
- **該当するディレクトリ**:

    | ディレクトリ | `TEST_SRCS` | 目的 |
    | --- | --- | --- |
    | cjson `libcjsonTest/mockCjsonTest/` | テスト ディレクトリの `caller_info.c`、`caller_info_cpp.cc` | mock ライブラリ `mock_cjson` が、C と C++ の呼び出し元の情報を記録することの試験 |
    | lua `libluaTest/mockLuaTest/` | 同上 | `mock_lua` の同じ試験 |
    | sqlite `libsqlite3Test/mockSqlite3Test/` | 同上 | `mock_sqlite3` の同じ試験 |
    | zlib `libzlibTest/mockZlibTest/` | 同上 | `mock_zlib` の同じ試験 |
    | openssl `mockOpensslTest/` | テスト ディレクトリの `openssl_calls.c` | `mock_openssl` の試験 |
    | porter `integration/porterCancelFailureTest/` | cplat の `socket_linux.c`、`socket_windows.c`、`socket_watch_linux.c`、`socket_watch_windows.c` | OS の mock (`mock_socket` など) を cplat のソケットの実装に効かせ、起床通知の失敗の回収を確かめる統合テスト (`makepart.mk` の 1〜4 行目のコメント) |

- **規範との関係**: mock の試験の 5 つは、試験の対象が mock ライブラリで、製品ソースではありません。規則どおりの名前 (`callerInfoTest` など) は、試験の内容を表しません。`porterCancelFailureTest` は、規範の「統合テストは `TEST_SRCS` を宣言しない」に合いませんが、`ADD_SRCS` へ移すと OS の mock が効かなくなり、試験が成り立ちません。
- **各案の具体例**:

    ```text
    案 A: 規範に例外を加え、名前と形を変えない
    how-to-test.md (趣旨): override ヘッダーによる置換を効かせるために、製品ソースのカバレッジ以外の目的で
    TEST_SRCS を使う場合 (mock ライブラリの試験の補助ソース、統合テストでの OS の mock の注入) は、
    理由を makepart.mk に書いたうえで認める。mock ライブラリの試験のディレクトリ名は「mock ライブラリ名 + Test」とする。

    案 B: mock ライブラリの試験だけを例外にし、porterCancelFailureTest は規則に合う形へ直す
    (直し方は、OS の mock に頼らない試験への書き換えを含めて、追加の確認項目で決める)
    ```

**Answer**

選択方式: 単一選択

- [x] A: (推奨) 規範に例外を加え、6 つのディレクトリの名前と形を変えない。
- [ ] B: mock ライブラリの試験の 5 つだけを例外にし、`porterCancelFailureTest` は規則に合う形へ直す (直し方は追加の確認項目で決める)。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 13:40:47 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 13:40: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: 試験の目的が成り立つことを優先しました。  
理由: 6 つとも、override による置換を効かせる手段が `TEST_SRCS` しかなく、規則どおりの形にすると試験の目的が成り立ちません。規則の目的 (製品ソースのカバレッジの帰属先を 1 つにすること) は、mock の試験の補助ソースでは損なわれません。`porterCancelFailureTest` も規則に合わせることを優先する場合は案 B ですが、試験の方法の変更が要ります。

**Related**

[Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い)、[Q-025](#q-025-os-ごとに分けたソースのテストの名前と形)

### Q-029 同じソースを対象にしリンクの構成が異なるディレクトリ

**Status**

解決済み

**Question**

同じソースを `TEST_SRCS` に持ち、リンクするライブラリが異なる 2 つのテスト ディレクトリを、どう扱いますか。

**Context**

- **経緯と背景**: [Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) の回答 (C) で、1 本のソースを複数のディレクトリが対象にしているテストを直すと決まりました。規範の「ソース 1 本につきテスト ディレクトリは 1 つとする」は、1 つのディレクトリの中でファイルを分けることを求めています。次の 2 本のソースは、2 つのディレクトリでリンクの構成が異なるため、そのまま 1 つのディレクトリに入れられません。
- **該当するディレクトリ**:

    | 対象ソース | ディレクトリ (件数) | リンクの構成 |
    | --- | --- | --- |
    | porter `prod/src/cmd/porter-test/porter-test.c` | `cmd/porterTestOutputTest/` (24) | 実ライブラリの `porter`、`mock_cplat`、`mock_libc` |
    | | `cmd/porterTestOutputTracerTest/` (1) | `mock_porter`、`mock_cplat`、`mock_libc` |
    | struct-meta `prod/libsrc/struct_meta/meta/index.c` | `structMetaIndexTest/` (9) | 実ライブラリの `cplat`、`mock_libc` |
    | | `structMetaIndexFailureTest/` (5) | `mock_cplat`、`mock_libc` |

- **mock の性質**: `mock_cplat` は、既定で実際の libcplat へ処理を委ねます (`app/cplat/test/libsrc/mock_cplat/mock_cplat.cc`)。`mock_porter` は実際の porter へ委ねず、既定では固定の値を返します (例: `mock_porter.cc` の 62 行目で `potr_tracer_get()` は `nullptr`)。
- **規則どおりの名前**: 統合する場合のディレクトリ名は、`porter-testTest/` (ハイフンを含むソースの規則) と `indexTest/` です。中のファイル名は [Q-024](#q-024-複数のファイルを持つディレクトリの改名でのファイル名) の回答に従います。
- **各案の違い**:
    - 案 A: 2 本とも統合し、リンクの構成を mock の側にそろえます。`index.c` は `mock_cplat` が実体へ委ねるため、`structMetaIndexTest` の本体は変えずに済む見込みです。`porter-test.c` は、`porterTestOutputTest` の 24 件のうち実際の porter の動作に頼る箇所を、`mock_porter` の期待値に書き換えます。
    - 案 B: 統合せず、「リンクの構成が異なる場合に限り、同じソースを対象にする 2 つ目のディレクトリを認める」例外と、その名前の付け方を `how-to-test.md` に加えます。カバレッジは 2 つに分かれて計上されたままです。
    - 案 C: `index.c` だけを案 A で統合し、`porter-test.c` は案 B の例外にします。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) 2 本とも統合し、リンクの構成を mock の側にそろえる (`porter-test.c` はテストの書き換えを含む)。
- [ ] B: 統合せず、リンクの構成が異なる場合の例外を `how-to-test.md` に加える。
- [ ] C: `index.c` だけを統合し、`porter-test.c` は例外にする。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 13:40:47 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 13:40: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: 例外を設けずに規範に合わせること ([Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) の回答 C と [Q-023](#q-023-staticaccesstest-の規則との違いの書き方) の補足の方針) を優先しました。  
理由: 統合すると、カバレッジの重複計上がなくなります。`porter-test.c` の 24 件の書き換えは、テストの本体の変更を伴うため、作業量とテストの意味が変わる危険を抑えることを優先する場合は案 C です。

**Related**

[Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い)、[Q-024](#q-024-複数のファイルを持つディレクトリの改名でのファイル名)

### Q-030 大文字の続くソース名の lowerCamelCase 化

**Status**

解決済み

**Question**

大文字の続く語を含むソース `cJSON_JSONC.c` のテスト ディレクトリ名を、どの形にしますか。

**Context**

- **経緯と背景**: [Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) の回答 (C) で直すと決まったテストのうち、cjson の `test/src/cmd/cjsonTest/` の対象ソースは `prod/libsrc/cjson/jsonc/cJSON_JSONC.c` です。規範は「対象ソースのファイル名を lowerCamelCase 化」と定めていますが、`JSON` のような大文字の続く語をどう変換するかは定めていません。該当はこの 1 ディレクトリだけです。
- **現状**: ディレクトリには `cjsonTest.cc` (`cjsonTest`、3 件) と `cjsonJsoncTest.cc` (`cjsonJsoncTest`、9 件) があります。`TEST_SRCS` は `cJSON_JSONC.c`、`ADD_SRCS` は `cJSON.c`、`cJSON_Utils.c`、`integer/cJSON_Integer.c` です。中のファイル名の扱いは [Q-024](#q-024-複数のファイルを持つディレクトリの改名でのファイル名) の回答に従います。
- **各案の具体例**:

    ```text
    案 A: 語ごとに先頭だけを大文字にし、ほかを小文字にする      -> cmd/cjsonJsoncTest/
    案 B: ソースの大文字と小文字を保つ                          -> cmd/cJSONJSONCTest/
    案 C: 先頭の語 (cJSON) を大文字の続きとみなして小文字化    -> cmd/cJsonJsoncTest/
    ```

    - 案 A は、既存のファイル名とスイート名 `cjsonJsoncTest` と同じ形です。
    - 案 B は、ソースの名前をそのまま残しますが、語の区切りが読み取りにくくなります。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) `cjsonJsoncTest/` にする。
- [ ] B: `cJSONJSONCTest/` にする。
- [ ] C: `cJsonJsoncTest/` にする。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 13:40:47 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 13:40: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: 既存のテストの名前との一貫性を優先しました。  
理由: 同じディレクトリのファイル名とスイート名が、すでに案 A の形 (`cjsonJsoncTest`) です。該当は 1 つだけのため、変換の規則を `how-to-test.md` に加えることは提案していません。

**Related**

[Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い)、[Q-024](#q-024-複数のファイルを持つディレクトリの改名でのファイル名)

### Q-031 TEST_SRCS を持たない integration の外のテスト

**Status**

解決済み

**Question**

`TEST_SRCS` を持たず、`test/src/integration/` の外に置かれているテストを、この案件の範囲に含めますか。

**Context**

- **経緯と背景**: [Q-021](#q-021-override-sample-のテストを規則に合わせる形) の回答 (B) で、`TEST_SRCS` を持たない `override-sampleTest` (結合の試験) を `integration/` へ移すと決まりました。規範は「`TEST_SRCS` を空にしない」(例外はライブラリ全体を対象とする検査で、理由を `makepart.mk` に書く) と「統合テストは `TEST_SRCS` を宣言しない」を定めています。[Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) の回答 (C) が直すと決めた 3 種類には、この形は含まれていません。同じ走査で、次の 11 ディレクトリが見つかりました (公開シンボル表の照合の `exportTest` は、規範の例外に当たるため除きます)。
- **該当するディレクトリ**:

    | app | ディレクトリ | `makepart.mk` の理由のコメント |
    | --- | --- | --- |
    | cjson | `cmd/cjsonJsoncDynamicLoadTest/`、`cmd/cjsonIntegerTest/` | あり (ビルド済みライブラリの動作確認、動的読み込みの確認) |
    | lua | `cmd/luaTest/` | あり (ビルド済みライブラリの動作確認) |
    | sqlite | `cmd/sqliteTest/` | あり (同上) |
    | zlib | `cmd/zlibTest/` | なし |
    | cplat | `libcplatTest/errorContractTest/` | あり (公開 API 全件の契約の横断的な検査) |
    | cplat | `libcplatTest/base/platformFeatureTest/`、`libcplatTest/sync/atomicTest/`、`libcplatTest/crt/parseMockTest/` | あり (ヘッダーだけの検査、mock の委譲の検査) |
    | struct-meta | `structMetaCatalogTest/` | あり (公開 API の端から端までの確認) |
    | process-orchestration-sample | `libprocess_orchestrationTest/ipcUnitTest/` | `makepart.mk` なし (改名 R-15 と分割 S-20 の対象。別の案件で cplat へ移設する) |

- **各案の違い**:
    - 案 A: この案件の範囲外とし、この案件の残課題一覧に記録します。受入条件 AC-02 の判定から除きます。
    - 案 B: 範囲に含めます。複数のコンポーネントを実際に動かす試験は `integration/` へ移し、規範の例外に当たらない残り (ヘッダーだけの検査など) の扱いは、追加の確認項目で決めます。

**Answer**

選択方式: 単一選択

- [ ] A: (推奨) この案件の範囲外とし、残課題一覧に記録する。
- [x] B: 範囲に含め、結合の試験は `integration/` へ移す。残りの扱いは追加の確認項目で決める。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 13:40:47 JST

**Assessment**

選択は B です。推奨と異なり、`TEST_SRCS` を持たない integration の外の 11 ディレクトリを範囲に含め、複数のコンポーネントを実際に動かす試験は `integration/` へ移します。規範の例外に当たらない残りの扱いは、追加の Q で確認します。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 13:40: 回答 (B)。解決済み。

**Recommendation**

推奨: A  
優先した基準: [Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) で範囲に加えた 3 種類に、範囲をとどめることを優先しました。  
理由: 11 のうち 10 は `makepart.mk` に理由のコメントがあり、多くは規範の例外 (ライブラリ全体の検査) に近い形です。どこまでが例外に当たるかの判断が、ディレクトリごとに要ります。規範との厳密な一致を優先する場合は案 B です。

**Related**

[Q-021](#q-021-override-sample-のテストを規則に合わせる形)、[Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い)

### Q-032 再構成のコミットの分け方

**Status**

解決済み

**Question**

ディレクトリの統合、`TEST_SRCS` の変更、テストの移動を、どのコミットに入れますか。

**Context**

- **経緯と背景**: [Q-019](#q-019-改名と分割のコミットの分け方) の回答 (A) で、リポジトリごとに改名のコミットと分割のコミットを分けると決まりました。[Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) の回答 (C) で、名前の変更と分割のほかに、次の変更 (以下、再構成と呼びます) が加わります。
    - ディレクトリの統合 ([Q-029](#q-029-同じソースを対象にしリンクの構成が異なるディレクトリ) など)
    - `TEST_SRCS` から `ADD_SRCS` への移動と、ディレクトリの新設 ([Q-026](#q-026-主たる対象が名前から決まるディレクトリの残りのソース)、[Q-027](#q-027-主たる対象が名前から決まらないディレクトリの扱い))
    - テストの別のディレクトリへの移動と、それに伴うテストの本体の変更
- 改名は `TEST_SRCS` を変えず、テストの結果も変わりません。再構成は `TEST_SRCS` とリンクの構成を変えるため、カバレッジの値とテストの通り方が変わることがあります。対象のリポジトリは、testfw、porter、cplat、cjson、zlib、ルートです (回答によって lua、sqlite、openssl が加わります)。
- **各案の違い**:
    - 案 A: リポジトリごとに、改名、分割、再構成の 3 つのコミットに分けます。改名のコミットは `TEST_SRCS` を変えない名前の変更だけ (R-19 の `override-sample` の移動を含む) です。どのコミットの時点でも、ビルドとテストが通る状態にします。
    - 案 B: 再構成を、確認項目の種類 (OS ごとのソース、主たる対象が決まるもの、決まらないもの、統合) ごとに別のコミットにします。コミットの数が増えます。
    - 案 C: 改名と再構成を 1 つのコミットにまとめ、分割だけを分けます。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) リポジトリごとに、改名、分割、再構成の 3 つのコミットに分ける。
- [ ] B: 再構成を、確認項目の種類ごとに別のコミットにする。
- [ ] C: 改名と再構成を 1 つのコミットにまとめ、分割だけを分ける。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 13:40:47 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 13:40: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: [Q-019](#q-019-改名と分割のコミットの分け方) と同じく、差分のレビューのしやすさと履歴の追跡を優先しました。  
理由: 再構成はカバレッジとテストの通り方を変えるため、結果の変わらない改名と分けると、どのコミットで何が変わったかを確かめやすくなります。再構成の中の変更を細かく追えることを優先する場合は案 B です。

**Related**

[Q-019](#q-019-改名と分割のコミットの分け方)、[Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い)

### Q-033 追加のサブモジュールとタグの移動の案件の順序

**Status**

解決済み

**Question**

範囲の拡大で書き込み先に加わるサブモジュール (cjson、zlib、および回答によって lua、sqlite、openssl) への、この案件と案件 261205-test-tag-placement の書き込みの順序を、どうしますか。

**Context**

- **経緯と背景**: [Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) の回答 (C) で、サブモジュール cjson (`cmd/cjsonTest/` の改名) と zlib (`cmd/sampleTest/` の改名) が書き込み先に加わりました。[Q-028](#q-028-カバレッジ以外の目的で-test_srcs-を使うテスト) が案 A 以外の場合は、lua、sqlite、openssl も加わります。
- **相手の案件**: 案件 261205-test-tag-placement (最終仕様の承認待ち) は、作業の単位 U27 で、これらのサブモジュールのテスト ファイル (`cjsonTest/cjsonJsoncTest.cc`、`mockCjsonTest.cc`、`mockOpensslTest.cc`、`mockSqlite3Test.cc`、`mockLuaTest.cc`、`mockZlibTest.cc`) の確認のタグを移します。U28 で、ルートの app の `structMetaSampleIoTest`、`sampleFilterShareClockTest` などのファイルも変えます。
- **既存の順序**: この案件の最終仕様は、cplat とルートの app について、この案件の改名と分割を先にし、タグの移動を改名と分割の後のファイルに適用するとしています。
- **各案の違い**:
    - 案 A: 追加のサブモジュールも、cplat とルートの app と同じく、この案件を先にします。案件 261205-test-tag-placement は、移動と改名の後のパスに対してタグを移します。
    - 案 B: 追加のサブモジュールは、案件 261205-test-tag-placement を先にします。この案件は、タグの移動の後のファイルを改名・再構成します。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) この案件を先にする (cplat とルートの app と同じ順序)。
- [ ] B: 案件 261205-test-tag-placement を先にする。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 13:40:47 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 13:40: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: リポジトリの間で順序の方針をそろえることを優先しました。  
理由: cplat とルートの app と同じ順序にすると、相手の案件はすべてのリポジトリで改名の後のパスを使えばよく、案件の間の調整が 1 通りで済みます。相手の案件を早く完了させることを優先する場合は案 B です。

**Related**

[Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い)、[Q-028](#q-028-カバレッジ以外の目的で-test_srcs-を使うテスト)

### Q-034 TEST_SRCS を持たないテストの残りの扱い

**Status**

解決済み

**Question**

`TEST_SRCS` を持たず `integration/` の外にある 11 ディレクトリのうち、`integration/` へ移す 2 つを除いた残りの 9 ディレクトリを、どの形にしますか。

**Context**

- **経緯と背景**: [Q-031](#q-031-test_srcs-を持たない-integration-の外のテスト) の回答 (B) で、11 ディレクトリを範囲に含め、複数のコンポーネントを実際に動かす試験は `integration/` へ移すと決まりました。規範の例外に当たらない残りの扱いは、この確認項目で決めます。規範 (`framework/testfw/docs/how-to-test.md`) の「TEST_SRCS を空にしない」は、例外を「ライブラリ全体を対象とする検査 (公開シンボル表の照合など)」に限り、理由を `makepart.mk` に書くと定めています。「統合テストは TEST_SRCS を宣言しない」は、複数のコンポーネントを実際にリンクして動作を検証する統合テストを定めています。
- **11 ディレクトリの分類** (2026-12-06、ルート 2787f2af、cplat 581c0bbf、cjson 9a2d518、zlib 582690d、lua cd84249、sqlite b940ac4 の作業ツリーで、`makepart.mk` とテストを確認):

    | app | ディレクトリ | 試験の内容 (件数) | リンク | 分類 |
    | --- | --- | --- | --- | --- |
    | struct-meta | `structMetaCatalogTest/` | 実行時にヘッダーを解析する経路の、公開 API の端から端までの確認 (6) | `cplat`、`struct_meta` | `integration/` へ移す (2 つのライブラリを実際に動かす) |
    | process-orchestration-sample | `libprocess_orchestrationTest/ipcUnitTest/` | IPC のクライアント、サーバー、転送路を実際のライブラリで動かす試験 (16) | `process_orchestration`、`cplat` | `integration/` へ移す (同上) |
    | cjson | `cmd/cjsonJsoncDynamicLoadTest/` | `libcjson_app` を動的に読み込んだ後のスレッド局所の状態の確認 (1) | `dl` (Linux) | 種類 1: ビルド済みライブラリの動作確認 |
    | cjson | `cmd/cjsonIntegerTest/` | `cjson_app` の整数拡張 API の動作確認 (12) | `cjson_app` | 種類 1 |
    | lua | `cmd/luaTest/` | `lua_app` の API の動作確認 (3) | `lua_app` | 種類 1 |
    | sqlite | `cmd/sqliteTest/` | `sqlite3_app` の API の動作確認 (3) | `sqlite3_app` | 種類 1 |
    | zlib | `cmd/zlibTest/` | `zlib_app` の API の動作確認 (8)。`makepart.mk` に理由のコメントがない | `zlib_app` | 種類 1 |
    | cplat | `libcplatTest/base/platformFeatureTest/` | `<cplat/base/platform.h>` を先頭に取り込んだときの `_GNU_SOURCE` の検査 (1) | なし | 種類 2: ヘッダーだけの検査 |
    | cplat | `libcplatTest/sync/atomicTest/` | `static inline` 関数だけで構成される `atomic.h` の契約の検査 (8 ファイル、46) | `cplat` (並行性の試験のスレッドのため) | 種類 2 |
    | cplat | `libcplatTest/crt/parseMockTest/` | `mock_cplat` の整数の解析の関数が、mock を注入しない場合と注入した場合に実際の libcplat へ委ねることの検査 (4)。整数の解析の API の追加 (a5332f8f) と同時に追加 | `mock_cplat` | 種類 3: mock の委譲の検査 |
    | cplat | `libcplatTest/errorContractTest/` | `detail_out` を持つ公開 API 全件の契約の横断的な検査 (4) | `cplat` | 種類 4: 公開 API 全件の契約の検査 |

    種類 1 の 5 つは、いずれも app が提供する 1 つの共有ライブラリを、ビルド済みのまま呼び出します。lua、sqlite、cjson の `makepart.mk` は「ソース自体のカバレッジ計測ではなく、動的ライブラリ API の動作確認を目的とする」と書いています。[Q-036](#q-036-cjson-の-cjsontestcc-の扱い) の回答によっては、cjson の `cmd/cjsonTest/` も種類 1 に加わります。種類 2 は、対象が `.c` を持たないため、`TEST_SRCS` に指定できるソースがありません。種類 4 は、ライブラリ全体を対象とする検査で、`makepart.mk` は規範の例外として理由を書いています。

- **各案の具体例**:

    ```text
    案 A: 4 種類すべてを規範の例外として認める
    how-to-test.md (趣旨): 例外は、(1) ライブラリ全体を対象とする検査 (公開シンボル表の照合、公開 API 全件の契約の検査、
      ビルド済みライブラリの動作確認)、(2) ヘッダーだけで実装された対象の検査、(3) mock ライブラリ自体の検査に限る。
    9 ディレクトリの名前と置き場所は変えない。理由のコメントがない app/zlib/test/src/cmd/zlibTest/makepart.mk に書き足す。

    案 B: 例外を「ライブラリ全体の検査」と「ヘッダーだけの検査」に限り、ほかは形を変える
    種類 1 -> integration/ へ移す (名前は Q-035 の回答に従う。各リポジトリに integration/makefile を新設)
      app/cjson/test/src/cmd/cjsonJsoncDynamicLoadTest/ -> app/cjson/test/src/integration/<名前>/
      app/cjson/test/src/cmd/cjsonIntegerTest/          -> app/cjson/test/src/integration/<名前>/
      app/lua/test/src/cmd/luaTest/                     -> app/lua/test/src/integration/<名前>/
      app/sqlite/test/src/cmd/sqliteTest/               -> app/sqlite/test/src/integration/<名前>/
      app/zlib/test/src/cmd/zlibTest/                   -> app/zlib/test/src/integration/<名前>/
    種類 2 -> 例外として残し、ディレクトリ名をヘッダーのファイル名から導く
      libcplatTest/base/platformFeatureTest/platformFeatureTest.cc -> libcplatTest/base/platformTest/platformTest.cc
      libcplatTest/sync/atomicTest/ (atomic.h から導いた名前のため変更なし)
    種類 3 -> libcplatTest/crt/parseMockTest/ を削除する
    種類 4 -> 例外として残す (libcplatTest/errorContractTest/ は変更なし)

    案 C: 案 B のうち、種類 3 だけを削除せず、mock ライブラリの試験の名前 (Q-028 の回答) で残す
      libcplatTest/crt/parseMockTest/parseMockTest.cc -> libcplatTest/mockCplatTest/mockCplatTest.cc
      (例外の (3) mock ライブラリ自体の検査を加える)
    ```

    - 案 A は、変更が規範の文面とコメントの追記だけです。例外が 3 つに増えます。
    - 案 B は、種類 1 を既存の規則「統合テストは TEST_SRCS を宣言しない」で扱い、例外の追加をヘッダーだけの検査の 1 つにとどめます。書き込み先に lua と sqlite が加わります。種類 3 は、mock の委譲を確かめるための試験で、mock を使う各テストの既定の動作としても委譲が働きます。
    - 案 C は、案 B と同じですが、mock の委譲の検査を残します。

**Answer**

選択方式: 単一選択

- [ ] A: 4 種類すべてを規範の例外として認め、9 ディレクトリの名前と置き場所を変えない。
- [x] B: (推奨) 例外を「ライブラリ全体の検査」と「ヘッダーだけの検査」に限る。種類 1 は `integration/` へ移し、種類 2 はヘッダー名から名前を導き、種類 3 は削除し、種類 4 は残す。
- [ ] C: 案 B のうち、種類 3 を削除せず、`mockCplatTest/` として mock ライブラリの試験の例外で残す。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 14:23:30 JST

**Assessment**

選択は B (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 14:23: 回答 (B)。解決済み。

**Recommendation**

推奨: B  
優先した基準: 例外を最小にして規範に合わせること ([Q-022](#q-022-ディレクトリ名と対象ソースの対応の不適合の扱い) の回答 C、[Q-023](#q-023-staticaccesstest-の規則との違いの書き方) の補足、[Q-031](#q-031-test_srcs-を持たない-integration-の外のテスト) の回答 B の方針) を優先しました。  
理由: 種類 1 は、ビルド済みのライブラリをそのまま動かし、カバレッジの充足を目的としないため、統合テストの既存の規則で扱えます。種類 2 は `TEST_SRCS` に指定できるソースがないため、例外が避けられません。種類 3 は、mock の自己検査を委譲の確認のために作り、用が済んだら削除する方針が、これまでの対話でユーザーから示されています。種類 4 は、規範の例外の「ライブラリ全体を対象とする検査」に当たります。mock の自己検査を残すことを優先する場合は案 C、変更量を抑えることを優先する場合は案 A です。

**Related**

[Q-028](#q-028-カバレッジ以外の目的で-test_srcs-を使うテスト)、[Q-031](#q-031-test_srcs-を持たない-integration-の外のテスト)、[Q-035](#q-035-integration-へ移すテストの名前)、[Q-036](#q-036-cjson-の-cjsontestcc-の扱い)

### Q-035 integration へ移すテストの名前

**Status**

解決済み

**Question**

`integration/` へ移すテストのディレクトリ名を、どの形にしますか。

**Context**

- **経緯と背景**: [Q-031](#q-031-test_srcs-を持たない-integration-の外のテスト) の回答 (B) で、struct-meta の `structMetaCatalogTest/` と process-orchestration-sample の `libprocess_orchestrationTest/ipcUnitTest/` を `integration/` へ移すと決まりました。[Q-034](#q-034-test_srcs-を持たないテストの残りの扱い) の回答が B または C の場合は、種類 1 の 5 ディレクトリも移します。規範は、統合テストのディレクトリ名を定めていません。
- **既存の統合テストの名前** (2026-12-06):

    | app | ディレクトリ |
    | --- | --- |
    | cplat | `integration/hashtable/hashtableIntegrationTest/`、`integration/trace/traceFileIntegrationTest/`、`integration/trace/etwSessionIntegrationTest/` |
    | string-catalog-sample | `integration/catalogIntegrationTest/` |
    | override-sample | `integration/overrideSampleIntegrationTest/` ([Q-021](#q-021-override-sample-のテストを規則に合わせる形) の回答で新設) |
    | porter | `integration/certificateTest/`、`configFileLoadTest/`、`porterCancelFailureTest/`、`porterSendRecvTest/`、`tcpServerPreforkTest/` |
    | process-orchestration-sample | `integration/orchestrationE2ETest/` |

- **ファイル名**: ディレクトリ名を変える場合は、[Q-024](#q-024-複数のファイルを持つディレクトリの改名でのファイル名) の回答 (C) で、中のすべてのファイル名とスイート名を新しいディレクトリ名の語幹で始めます。`ipcUnitTest.cc` は、分割 S-20 で `ipcUnitTest.cc`、`ipcBackendTest.cc`、`ipcLinuxRawTest.cc` の 3 本になります。
- **各案の具体例**:

    ```text
    案 A: 名前を変えずに移す
    app/struct-meta/test/src/integration/structMetaCatalogTest/structMetaCatalogTest.cc
    app/process-orchestration-sample/test/src/integration/ipcUnitTest/
       +- ipcUnitTest.cc、ipcBackendTest.cc、ipcLinuxRawTest.cc
    (種類 1 を移す場合: integration/luaTest/、integration/zlibTest/ など)

    案 B: 末尾を IntegrationTest にそろえる
    app/struct-meta/test/src/integration/structMetaCatalogIntegrationTest/structMetaCatalogIntegrationTest.cc
    app/process-orchestration-sample/test/src/integration/ipcIntegrationTest/
       +- ipcIntegrationTest.cc、ipcIntegrationBackendTest.cc、ipcIntegrationLinuxRawTest.cc
    (種類 1 を移す場合: integration/luaIntegrationTest/、integration/zlibIntegrationTest/、
     integration/cjsonIntegerIntegrationTest/、integration/cjsonJsoncDynamicLoadIntegrationTest/ など)
    ```

    - 案 A は、名前の変更がありません。`ipcUnitTest` は、統合テストの置き場所で「Unit」を名前に含みます。
    - 案 B は、porter 以外の app の統合テストの形 (6 のうち 5) と、[Q-021](#q-021-override-sample-のテストを規則に合わせる形) の回答の形にそろいます。`ipcUnitTest` の「Unit」は除きます。スイート名とサブ手順の名前も変わります。

**Answer**

選択方式: 単一選択

- [ ] A: 名前を変えずに `integration/` へ移す。
- [x] B: (推奨) 末尾を `IntegrationTest` にそろえた名前にする (`structMetaCatalogIntegrationTest`、`ipcIntegrationTest` など)。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 14:23:30 JST

**Assessment**

選択は B (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 14:23: 回答 (B)。解決済み。

**Recommendation**

推奨: B  
優先した基準: 同じ置き場所の名前の一貫性と、[Q-021](#q-021-override-sample-のテストを規則に合わせる形) の回答との一致を優先しました。  
理由: porter 以外の app の統合テスト 6 のうち 5 (この案件で新設する `overrideSampleIntegrationTest` を含む) が `IntegrationTest` で終わります。porter の 5 つは、この形ではありません。`ipcUnitTest` の名前は、統合テストへ移した後の内容と合いません。変更量を抑えることを優先する場合は案 A です。

**Related**

[Q-021](#q-021-override-sample-のテストを規則に合わせる形)、[Q-024](#q-024-複数のファイルを持つディレクトリの改名でのファイル名)、[Q-031](#q-031-test_srcs-を持たない-integration-の外のテスト)、[Q-034](#q-034-test_srcs-を持たないテストの残りの扱い)

### Q-036 cjson の cjsonTest.cc の扱い

**Status**

解決済み

**Question**

cjson の `cmd/cjsonTest/` を `cmd/cjsonJsoncTest/` に改めるとき、JSONC を試験していない `cjsonTest.cc` の 3 件を、どこに置きますか。

**Context**

- **経緯と背景**: [Q-030](#q-030-大文字の続くソース名の-lowercamelcase-化) の回答 (A) で、`cJSON_JSONC.c` のテスト ディレクトリ名は `cmd/cjsonJsoncTest/` に決まりました。[Q-024](#q-024-複数のファイルを持つディレクトリの改名でのファイル名) の回答 (C) に従って `cjsonTest.cc` の接頭辞を新しいディレクトリ名に合わせると `cjsonJsoncTest.cc` になり、既存の `cjsonJsoncTest.cc` (9 件) と名前が重なります。規範と回答からは、名前が一意に決まりません。
- **ファイルの事実** (2026-12-06、cjson 9a2d518):
    - `cjsonTest.cc` (スイート `cjsonTest`、3 件) は、`cjson_app_cJSON_Parse()` などで JSON の解析と出力の往復、不正な JSON の拒否、`cjson_app_cJSONUtils_MergePatch()` の適用を確かめます。呼び出すのは `cJSON.c` と `cJSON_Utils.c` の関数で、どちらもこのディレクトリの `ADD_SRCS` です (外部由来のソース)。対象ソースの `cJSON_JSONC.c` は試験していません。
    - `cjsonJsoncTest.cc` (スイート `cjsonJsoncTest`、9 件) は、`cJSON_JSONC.c` を試験します。mock で割り当ての失敗を注入するフィクスチャを持ちます。
    - 呼び出している関数は、ビルド済みの `cjson_app` ライブラリの公開ヘッダー (`prod/include/cJSON.h`、`cJSON_Utils.h`) にあり、`cmd/cjsonIntegerTest/` は `LIBS += cjson_app` で同じ形の関数を呼び出しています。
    - lua、sqlite、zlib は、ライブラリ名に `Test` を付けた `cmd/luaTest/`、`cmd/sqliteTest/`、`cmd/zlibTest/` で、ビルド済みライブラリの動作を確かめています。外部由来のソースのカバレッジは計測していません。
- **各案の具体例**:

    ```text
    案 A: cjsonTest.cc を、ビルド済みライブラリの動作確認として cmd/cjsonTest/ に残し、JSONC の試験だけを移す
    app/cjson/test/src/cmd/cjsonTest/          LIBS += cjson_app (TEST_SRCS と ADD_SRCS を持たない。理由をコメントに書く)
       +- cjsonTest.cc                         (変更なし。扱いは Q-034 の種類 1 に従う)
    app/cjson/test/src/cmd/cjsonJsoncTest/     TEST_SRCS = cJSON_JSONC.c (ADD_SRCS といまの設定を引き継ぐ)
       +- cjsonJsoncTest.cc                    (変更なし)

    案 B: 3 件を cjsonJsoncTest.cc へまとめる
    app/cjson/test/src/cmd/cjsonJsoncTest/
       +- cjsonJsoncTest.cc   TEST_F(cjsonJsoncTest, ...) 12 件 (3 件は JSONC を試験しない)

    案 C: 試験する外部由来のソースごとにディレクトリを新設する
    app/cjson/test/src/cmd/cjsonTest/       TEST_SRCS = cJSON.c        (解析と出力の 2 件)
    app/cjson/test/src/cmd/cjsonUtilsTest/  TEST_SRCS = cJSON_Utils.c  (MergePatch の 1 件)
    app/cjson/test/src/cmd/cjsonJsoncTest/  TEST_SRCS = cJSON_JSONC.c  (9 件)
    ```

    - 案 A は、試験の対象と置き場所が一致し、lua、sqlite、zlib と同じ形になります。`cmd/cjsonTest/` は [Q-034](#q-034-test_srcs-を持たないテストの残りの扱い) の種類 1 に加わり、その回答によっては `integration/` へ移ります。
    - 案 B は、ディレクトリが 1 つで済みますが、JSONC のディレクトリに JSONC を試験しないテストが残ります。3 件は、割り当ての失敗を注入するフィクスチャの下で動きます。
    - 案 C は、外部由来のソース 2 本がカバレッジの集計の対象に加わります。2 本は 3 件の試験だけでは大半が未到達になります。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) `cjsonTest.cc` をビルド済みライブラリの動作確認として `cmd/cjsonTest/` に残し、JSONC の試験を `cmd/cjsonJsoncTest/` へ移す。
- [ ] B: 3 件を `cjsonJsoncTest.cc` へまとめ、`cmd/cjsonJsoncTest/` をファイル 1 本にする。
- [ ] C: 外部由来のソースごとに `cmd/cjsonTest/` と `cmd/cjsonUtilsTest/` を新設し、`TEST_SRCS` に指定する。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 14:23:30 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 14:23: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: 試験の対象とディレクトリの対象を一致させることと、外部由来のソースをカバレッジの集計に入れない既存の形 (lua、sqlite、zlib) にそろえることを優先しました。  
理由: 3 件はビルド済みライブラリの公開関数を呼ぶだけで、`cJSON_JSONC.c` の分岐を試験していません。案 B は対象の異なる試験が同じスイートに混ざり、案 C は外部由来のソースの低いカバレッジが集計に加わります。ディレクトリの数を抑えることを優先する場合は案 B です。

**Related**

[Q-024](#q-024-複数のファイルを持つディレクトリの改名でのファイル名)、[Q-030](#q-030-大文字の続くソース名の-lowercamelcase-化)、[Q-034](#q-034-test_srcs-を持たないテストの残りの扱い)

### Q-037 ファイル名の接頭辞の規則の規範への明記

**Status**

解決済み

**Question**

「複数のファイルを持つディレクトリでは、すべてのテスト ファイル名をディレクトリ名の語幹で始める」扱いを規範に明記し、この案件で改名しないディレクトリにも当てはめますか。

**Context**

- **経緯と背景**: [Q-024](#q-024-複数のファイルを持つディレクトリの改名でのファイル名) の回答 (C) で、改名、統合、移動をするディレクトリでは、すべてのテスト ファイルの名前とスイート名を、新しいディレクトリ名の語幹 (末尾の `Test` を除いた部分) で始めることになりました。質問は改名のときの扱いで、規範への明記と、改名しないディレクトリへの適用は決まっていません。規範 (`how-to-test.md` の「テスト ファイルとスイート名を一致させる」) は「テスト対象の関数ごとにテスト ファイルを分けられます」と定め、例は `sampleNameTest/` の中の `sampleFooTest.cc` と `sampleBarTest.cc` で、語幹 `sampleName` で始まっていません。
- **改名しないディレクトリで、語幹で始まらないテスト ファイル** (2026-12-06、`TEST` 系のマクロを含む `.cc` の走査。改名、統合、移動の対象を除く):

    | app | ディレクトリ | 語幹で始まらないファイル (本数/全体) |
    | --- | --- | --- |
    | cplat | `libcplatTest/crt/pathNameTest/` | `pathBasenameTest.cc`、`pathDirnameTest.cc`、`pathExtensionTest.cc`、`pathJoinTest.cc`、`pathStripExtensionTest.cc` (5/6) |
    | cplat | `libcplatTest/crt/stdioTest/` | `fgetsTest.cc`、`freopenTest.cc`、`scanfTest.cc`、`snprintfTest.cc` (4/5) |
    | cplat | `libcplatTest/crt/stdlibTest/` | `allocTest.cc`、`basicTypeParseTest.cc`、`envTest.cc`、`fixedWidthParseTest.cc`、`parseTest.cc` (5/5) |
    | cplat | `libcplatTest/crt/sysStatTest/` | `fileStatIsRegularTest.cc`、`makedirsTest.cc`、`pathConversionTest.cc`、`rmdirTest.cc`、`statTimestampTest.cc` (5/5) |
    | cplat | `libcplatTest/crt/unistdTest/` | `accessTest.cc`、`fdTest.cc`、`isattyTest.cc` (3/3) |
    | cplat | `libcplatTest/prompt/pinnedPromptTest/` | `pinnedFailureTest.cc` (1/3) |
    | cplat | `libcplatTest/prompt/promptEditTest/` | 分割 S-13 で生じる `promptUtf16Test.cc`、`promptEmojiWidthTest.cc` |
    | cplat | `libcplatTest/runtime/memoryLockTest/` | `secureZeroTest.cc` (1/2) |
    | cplat | `libcplatTest/string_catalog/stringCatalogFormatTest/` | `stringCatalogVerifyTest.cc` (1/2) |
    | cplat | `libcplatTest/string_catalog/stringCatalogRenderTest/` | `stringCatalogValidateTest.cc` (1/2) |
    | cplat | `integration/trace/etwSessionIntegrationTest/` | 分割 S-18 で生じる `etwSessionSubscribeIntegrationTest.cc` |
    | porter | `integration/porterSendRecvTest/` | `handleConcurrencyTest.cc`、`nonblockingStopIntegrationTest.cc`、`pathGroupReportTest.cc`、`tcpMultipathTest.cc`、`tcpAllocationFailureTest.cc` (R-01 の後) (5/6) |

    合計は cplat 11 ディレクトリの 29 本と、porter 1 ディレクトリの 5 本の 34 本です。

- **各案の具体例**:

    ```text
    案 A: 規範に書かず、この案件で改名、統合、移動するディレクトリだけに当てはめる
    libcplatTest/crt/stdlibTest/allocTest.cc   (変更なし)
    how-to-test.md の例 sampleNameTest/sampleFooTest.cc  (変更なし)

    案 B: 規範に明記し、改名しないディレクトリにも当てはめる
    how-to-test.md (趣旨): 複数のファイルを持つディレクトリでは、すべてのテスト ファイル名とスイート名を、
      ディレクトリ名の語幹で始める。例を sampleNameTest/sampleNameFooTest.cc、sampleNameBarTest.cc に改める。
    libcplatTest/crt/stdlibTest/allocTest.cc -> stdlibAllocTest.cc   TEST_F(stdlibAllocTest, ...)
    libcplatTest/prompt/promptEditTest/ の分割後 -> promptEditUtf16Test.cc、promptEditEmojiWidthTest.cc
    integration/porterSendRecvTest/tcpMultipathTest.cc -> porterSendRecvTcpMultipathTest.cc
    ```

    - 案 A は、変更が回答の範囲にとどまります。改名したディレクトリと改名しないディレクトリで、ファイル名の付け方が異なったまま残ります。
    - 案 B は、全体の付け方がそろい、走査 (AC-02) で検出できます。34 本のファイル名、スイート名、スイート名を含むサブ手順の名前が変わり、分割 S-13 と S-18 の新しいファイル名も変わります。

**Answer**

選択方式: 単一選択

- [ ] A: 規範に書かず、この案件で改名、統合、移動するディレクトリだけに当てはめる。
- [x] B: (推奨) 規範に明記して例を改め、改名しないディレクトリの 34 本もこの案件で直す。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 14:23:30 JST

**Assessment**

選択は B (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 14:23: 回答 (B)。解決済み。

**Recommendation**

推奨: B  
優先した基準: 規範と実体の一致と、規則を新設したときに既存のコードを同じ変更で移すことを優先しました。  
理由: [Q-024](#q-024-複数のファイルを持つディレクトリの改名でのファイル名) の回答 C の扱いを改名のときだけにとどめると、同じリポジトリの中で 2 通りの付け方が残り、次にテストを書く人が規則を推測できません。変更量を抑えることを優先する場合は案 A です。

**Related**

[Q-002](#q-002-命名の規則の明記)、[Q-024](#q-024-複数のファイルを持つディレクトリの改名でのファイル名)、[Q-038](#q-038-移し先のファイルと名前が重なる場合のファイル名)

### Q-038 移し先のファイルと名前が重なる場合のファイル名

**Status**

解決済み

**Question**

統合や移動で、ファイル名の接頭辞を新しいディレクトリ名に合わせると、移し先のほかのファイルと名前が重なる場合に、どの名前にしますか。

**Context**

- **経緯と背景**: [Q-024](#q-024-複数のファイルを持つディレクトリの改名でのファイル名) の回答 (C) で、移したファイルの名前は、先頭の元のディレクトリ名と共通する語を新しい語幹に置き換えます (例: `traceAllocFailureTest.cc` は `tracerAllocFailureTest.cc`)。元のディレクトリ名と同じ名前のファイル (例: `porterTestOutputTest.cc`) は、置き換えると新しいディレクトリ名と同じ名前になります。2 つのディレクトリを統合する場合や、既存のディレクトリへ移す場合は、名前が重なります。接頭辞の規則は名前の残りの部分を定めないため、名前が一意に決まりません。
- **重なる例** ([Q-026](#q-026-主たる対象が名前から決まるディレクトリの残りのソース)、[Q-027](#q-027-主たる対象が名前から決まらないディレクトリの扱い)、[Q-029](#q-029-同じソースを対象にしリンクの構成が異なるディレクトリ) の回答による):

    | 移すファイル (件数) | 移し先 | 置き換えた名前 | 重なる相手 |
    | --- | --- | --- | --- |
    | porter `cmd/porterTestOutputTest/porterTestOutputTest.cc` (24) と `cmd/porterTestOutputTracerTest/porterTestOutputTracerTest.cc` (1) | `cmd/porter-testTest/` (統合) | どちらも `porter-testTest.cc` | 互いに重なる |
    | struct-meta `structMetaIndexTest/structMetaIndexTest.cc` (9) と `structMetaIndexFailureTest/structMetaIndexFailureTest.cc` (5) | `indexTest/` (統合) | どちらも `indexTest.cc` | 互いに重なる |
    | porter `libporter/packetEmissionTest/packetEmissionTest.cc` (10) の一部 | 既存の `potrSendThreadTest/` など 4 ディレクトリ | `potrSendThreadTest.cc` など | 既存の主たるファイル |
    | cplat `clock/localTimeTest/localTimeTest.cc` のうち、`ADD_SRCS` へ移したことで失敗するテスト (着手時に判明) | 既存の `calendarTest/` など | `calendarTest.cc` など | 既存の主たるファイル |

- **各案の具体例**:

    ```text
    案 A: 元のディレクトリ名のうち、移し先の対象を表す語以外の語を残し、別のファイルにする
    cmd/porter-testTest/
       +- porter-testTest.cc         TEST_F(porter_testTest, ...)        (24。いまの porterTestOutputTest.cc)
       +- porter-testTracerTest.cc   TEST_F(porter_testTracerTest, ...)  (1。いまの porterTestOutputTracerTest.cc)
    indexTest/
       +- indexTest.cc               TEST_F(indexTest, ...)              (9)
       +- indexFailureTest.cc        TEST_F(indexFailureTest, ...)       (5)
    libporter/potrSendThreadTest/
       +- potrSendThreadPacketEmissionTest.cc   (packetEmissionTest.cc から移すテスト)
    clock/calendarTest/
       +- calendarLocalTimeTest.cc              (localTimeTest.cc から移すテスト)

    案 B: 移し先の同じ名前のファイルとスイートへまとめる
    cmd/porter-testTest/porter-testTest.cc   TEST_F(porter_testTest, ...) 25 件
    indexTest/indexTest.cc                   TEST_F(indexTest, ...) 14 件
    libporter/potrSendThreadTest/potrSendThreadTest.cc に、packetEmissionTest.cc から移すテストを加える
    ```

    - 案 A は、移すテストのフィクスチャと本体を変えずに済み、変更の前後のスイートの対応 (AC-03) を追えます。残す語がない場合 (元のディレクトリ名がすべて移し先の対象を表す語の場合) は、作業を止めて確認項目を追加します。
    - 案 B は、ファイルとスイートの数が増えません。フィクスチャが異なるテスト (`porterTestOutputTracerTest` は `mock_porter` の設定を持つ、`structMetaIndexFailureTest` は `mock_cplat` で失敗を注入する) は、1 つのフィクスチャへまとめ直します。

**Answer**

選択方式: 単一選択

- [x] A: (推奨) 元のディレクトリ名のうち、移し先の対象を表す語以外の語を残し、別のファイルにする。
- [ ] B: 移し先の同じ名前のファイルとスイートへまとめる。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 14:23:30 JST

**Assessment**

選択は A (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 14:23: 回答 (A)。解決済み。

**Recommendation**

推奨: A  
優先した基準: テストの本体とフィクスチャを変えずに移し、変更の前後を比べやすくすることを優先しました。  
理由: 案 B は、フィクスチャの異なるテストを 1 つにまとめ直す変更が、統合のたびに要ります。ファイルとスイートの数を抑えることを優先する場合は案 B です。

**Related**

[Q-024](#q-024-複数のファイルを持つディレクトリの改名でのファイル名)、[Q-026](#q-026-主たる対象が名前から決まるディレクトリの残りのソース)、[Q-027](#q-027-主たる対象が名前から決まらないディレクトリの扱い)、[Q-029](#q-029-同じソースを対象にしリンクの構成が異なるディレクトリ)、[Q-037](#q-037-ファイル名の接頭辞の規則の規範への明記)

### Q-039 OS の接尾辞を含む名前の既存のディレクトリの扱い

**Status**

解決済み

**Question**

[Q-025](#q-025-os-ごとに分けたソースのテストの名前と形) の回答で規範に加える OS ごとのソースの規則を、OS の接尾辞を含む名前の既存のテスト ディレクトリ (`promptLinuxTest` など) に、どう当てはめますか。

**Context**

- **経緯と背景**: [Q-025](#q-025-os-ごとに分けたソースのテストの名前と形) の回答 (A) で、「OS の接尾辞 (`_linux`、`_windows`) を除いた名前をディレクトリ名とし、同じ語幹の OS ごとのソース (と共通のソース) を 1 つのディレクトリの `TEST_SRCS` に並べる」規則を `how-to-test.md` に加えると決まりました。Q-025 は、OS ごとのソースを 1 つのディレクトリで試験している 10 ディレクトリを対象にしており、OS ごとのソースを別々のディレクトリで試験し、ディレクトリ名に接尾辞を含めている既存のディレクトリは扱っていません。これらはいまの規範 (ソースのファイル名をそのまま lowerCamelCase 化) には合っていますが、加える規則の文面をそのまま当てはめると、接尾辞を除いた名前へ改め、同じ語幹のソースを 1 つのディレクトリへまとめることになります。
- **接尾辞を含む名前の既存のディレクトリ** (2026-12-06。`TEST_SRCS` はそれぞれ 1 本):

    | app | ディレクトリ (`TEST_SRCS`) | 同じ語幹の組 | 同じ語幹の共通のソースのディレクトリ |
    | --- | --- | --- | --- |
    | cplat | `account/accountLinuxTest/` (`account_linux.c`)、`account/accountWindowsTest/` (`account_windows.c`) | あり | なし |
    | cplat | `account/accountTokenLinuxTest/`、`account/accountTokenWindowsTest/` | あり | なし |
    | cplat | `account/accountLsaWindowsTest/` (`account_lsa_windows.c`) | なし (Windows だけ) | なし |
    | cplat | `prompt/promptLinuxTest/`、`prompt/promptWindowsTest/` | あり | `prompt/promptTest/` (`prompt.c`) |
    | cplat | `service/serviceLinuxTest/`、`service/serviceWindowsTest/` | あり | `service/serviceTest/` (`service.c`。R-25 で `serviceCommonTest` から改名) |
    | cplat | `session/sessionLinuxTest/`、`session/sessionWindowsTest/` | あり | なし |
    | porter | `cmd/linux/tcpServerLinuxTest/`、`cmd/windows/tcpServerWindowsTest/` | あり | `cmd/tcpServerTest/` (`tcpServer.c`) |
    | process-orchestration-sample | `ipcTransportUnixLinuxTest/`、`ipcTransportUnixWindowsTest/` | あり | なし |
    | process-orchestration-sample | `ipcTransportPipeWindowsTest/` (`ipc_transport_pipe_windows.c`) | なし (Windows だけ) | なし |

    合計 16 ディレクトリです。組の片方しかないソースのうち、cplat の `runtime/stackLimitTest/` (`stack_limit_linux.c`)、`crt/tempDirTest/` (`temp_dir_windows.c`)、`crt/tempFileTest/` (`temp_file_windows.c`) は接尾辞を除いた名前で、Q-025 の回答で変えないと決まっています。同じ形の `accountLsaWindowsTest` と `ipcTransportPipeWindowsTest` は、接尾辞を含む名前です。`service/serviceLinuxTest/` の `TEST_SRCS` の `service_linux_events.c` は、再構成 (T-08) で `service/serviceLinuxEventsTest/` へ分けます (接尾辞が末尾にないため、この規則の対象外)。

- **各案の具体例**:

    ```text
    案 A: 別々のディレクトリで試験する形を規則の中で認め、片方しかないソースは接尾辞の有無のどちらも認める (変更なし)
    how-to-test.md (趣旨): 組を 1 つのディレクトリで試験する場合は接尾辞を除いた名前、
      組を OS ごとのディレクトリで試験する場合は接尾辞を含めた名前とする。
      組の片方しかないソースは、どちらの名前でもよい。

    案 B: 案 A と同じく別々の形を認め、片方しかないソースは接尾辞を除いた名前にそろえる
    how-to-test.md (趣旨): 組を OS ごとのディレクトリで試験する場合に限り、接尾辞を含めた名前とする。
    account/accountLsaWindowsTest/accountLsaWindowsTest.cc -> account/accountLsaTest/accountLsaTest.cc
    ipcTransportPipeWindowsTest/ (2 本)                    -> ipcTransportPipeTest/ (ipcTransportPipeTest.cc、
                                                              ipcTransportPipeProtectionTest.cc)

    案 C: 規則をそのまま当てはめ、同じ語幹のソースのテストを 1 つのディレクトリへまとめる
    service/serviceTest/   TEST_SRCS = service.c service_linux.c service_windows.c
                           (serviceTest、serviceLinuxTest、serviceWindowsTest の 3 つを統合)
    prompt/promptTest/     TEST_SRCS = prompt.c prompt_linux.c prompt_windows.c
    account/accountTest/、accountTokenTest/、accountLsaTest/、session/sessionTest/、
    porter の cmd/tcpServerTest/、process-orchestration-sample の ipcTransportUnixTest/、ipcTransportPipeTest/
    ```

    - 案 A は、変更がありません。組の片方しかないソースのディレクトリ名が 2 通りのまま残ります。
    - 案 B は、名前がソースと試験の形から一意に決まります。改名は 2 ディレクトリです。`ipcTransportPipeWindowsTest` は、案件 261205-process-orchestration-sample-backlog-phase3 で cplat へ移す対象です。
    - 案 C は、規則の文面と一致しますが、`SKIP_BUILD` で OS ごとにビルドを分けているディレクトリを統合し、OS ごとの mock の設定を `#if` で分け直す変更が 7 組に要ります。分割 S-06、S-07、S-14、S-15 の後のファイルも統合先へ移ります。

**Answer**

選択方式: 単一選択

- [ ] A: 別々のディレクトリで試験する形を規則の中で認め、片方しかないソースは接尾辞の有無のどちらも認める (変更なし)。
- [x] B: (推奨) 別々のディレクトリで試験する形を規則の中で認め、片方しかないソースは接尾辞を除いた名前にそろえる (2 ディレクトリを改名)。
- [ ] C: 規則をそのまま当てはめ、同じ語幹のソースのテストを 1 つのディレクトリへまとめる。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 14:23:30 JST

**Assessment**

選択は B (推奨) です。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 14:23: 回答 (B)。解決済み。

**Recommendation**

推奨: B  
優先した基準: 名前をソースと試験の形から一意に導けることと、[Q-025](#q-025-os-ごとに分けたソースのテストの名前と形) の回答の目的 (同じ API の試験を OS ごとに重複させない) を、ビルドの分け方を変えずに満たすことを優先しました。  
理由: 別々のディレクトリで試験している組は、それぞれ片方の OS だけでビルドされ、カバレッジも重複しません。案 C は、試験の重複を減らす効果に比べて、統合の変更が大きくなります。案 A は、同じ形のソースに 2 通りの名前が残ります。規則の文面との一致を優先する場合は案 C です。

**Related**

[Q-025](#q-025-os-ごとに分けたソースのテストの名前と形)、[Q-026](#q-026-主たる対象が名前から決まるディレクトリの残りのソース)

### Q-040 語幹を付けた名前で同じ語が重なる場合のファイル名

**Status**

解決済み

**Question**

ファイル名の先頭をディレクトリ名の語幹に合わせた結果、語幹と残りの部分に同じ語が重なる場合に、重なる語を残しますか。

**Context**

- **経緯と背景**: [Q-024](#q-024-複数のファイルを持つディレクトリの改名でのファイル名) の回答 (C) と [Q-037](#q-037-ファイル名の接頭辞の規則の規範への明記) の回答 (B) で、複数のファイルを持つディレクトリのすべてのテスト ファイル名とスイート名を、ディレクトリ名の語幹で始めることになりました。語幹で始まらないファイルは、ファイル名の先頭のうちディレクトリ名と共通する語を語幹に置き換え、共通する語がなければ語幹を前に付けます (例: `allocTest.cc` は `stdlibAllocTest.cc`、`pinnedFailureTest.cc` は `pinnedPromptFailureTest.cc`)。この規則をそのまま当てはめると、次の 2 本で、語幹に含まれる語が残りの部分にもう一度現れます。規則は重なる語の扱いを定めていないため、名前が一意に決まりません。
- **該当するファイル** (2026-12-06、cplat 581c0bbf。対象の 34 本を規則で変換して確認):

    | ディレクトリ (語幹) | いまのファイル名 (スイート名) | 規則をそのまま当てはめた名前 | 重なる語 |
    | --- | --- | --- | --- |
    | `libcplatTest/crt/sysStatTest/` (`sysStat`) | `statTimestampTest.cc` (`statTimestampTest`) | `sysStatStatTimestampTest.cc` | `Stat` |
    | `integration/trace/etwSessionIntegrationTest/` (`etwSessionIntegration`) | 分割 S-18 で生じる `etwSessionSubscribeIntegrationTest.cc` | `etwSessionIntegrationSubscribeIntegrationTest.cc` | `Integration` |

    再構成 (T-11、T-12、T-16 など) で着手時に名前を決めるファイルにも、同じ形が生じる可能性があります。

- **各案の具体例**:

    ```text
    案 A: 重なる語を残す (規則をそのまま当てはめる)
    crt/sysStatTest/sysStatStatTimestampTest.cc                                   TEST(sysStatStatTimestampTest, ...)
    integration/trace/etwSessionIntegrationTest/etwSessionIntegrationSubscribeIntegrationTest.cc

    案 B: 残りの部分から、語幹に含まれる語を除く
    crt/sysStatTest/sysStatTimestampTest.cc                                       TEST(sysStatTimestampTest, ...)
    integration/trace/etwSessionIntegrationTest/etwSessionIntegrationSubscribeTest.cc
    ```

    - 案 A は、規則に例外がなく、機械的に名前を導けます。同じ語が 2 回現れる名前が残ります。
    - 案 B は、名前が短く読みやすくなります。規則に「語幹に含まれる語は残りの部分から除く」を加えます。除いた結果、移し先のほかのファイルと名前が重なる場合は、[Q-038](#q-038-移し先のファイルと名前が重なる場合のファイル名) の回答と同じく、作業を止めて確認項目を追加します。

**Answer**

選択方式: 単一選択

- [ ] A: 重なる語を残す (規則をそのまま当てはめる)。
- [x] B: (推奨) 残りの部分から、語幹に含まれる語を除く。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足:

回答者: Tetsuo Honda  
回答日時: 2026-12-06 14:42:54 JST

**Assessment**

選択は B (推奨) です。語幹を付けた名前で、残りの部分にある語幹に含まれる語を除きます (`sysStatTimestampTest.cc`、`etwSessionIntegrationSubscribeTest.cc`)。未解決事項はなく、解決済みとします。

**History**

- 2026-12-06 14:42: 回答 (B)。解決済み。

**Recommendation**

推奨: B  
優先した基準: 名前を読んで対象を推測できることを優先しました。  
理由: 重なる語は区別の情報を持たず、`sysStatStatTimestampTest` は誤記と区別しにくい名前です。案 B の追加の規則は 1 文で済み、名前は引き続き機械的に導けます。規則の単純さを優先する場合は案 A です。

**Related**

[Q-024](#q-024-複数のファイルを持つディレクトリの改名でのファイル名)、[Q-037](#q-037-ファイル名の接頭辞の規則の規範への明記)、[Q-038](#q-038-移し先のファイルと名前が重なる場合のファイル名)

### Q-041 p7 の登録の破棄への対処の範囲

**Status**

解決済み

**Question**

p7 の登録が破棄される問題を、どこで直しますか。

**Context**

- **経緯と背景**: 最終仕様は、p7 の失敗の原因を特定できた場合は、修正の内容を確認項目として追加し、回答を得てから直すと定めています。2026-12-07 の反復で、p7 の起動の 15% から 20% (Windows) と 18% (Linux) が `[P7] stage=register_incomplete` で失敗しました。一時的な診断のビルドで、原因を次のとおり確かめました (詳細は残課題一覧の BL-004)。
    - p7 は `unicast_bidir_n1` のサーバーと `unicast_bidir` のクライアントを使います。接続の確立では、クライアントが先に CONNECTED になります。サーバー側のピアは、その 1 往復後に CONNECTED になります。
    - クライアントの `potr_service_send` は、自端の接続の状態だけを見て成功を返します。サーバーは、まだ CONNECTED でないピアからの DATA を破棄します。これは公開ヘッダー `porter_type.h` の仕様どおりの動作です。通番は進むため、再送もされません。
    - p7 は、サーバー側の接続を待たずに登録を 1 回だけ送ります。同じ通信種別の p2 は、送信の前にサーバー側の接続済みピア数を待っています。失敗した起動では、サーバーの接続済みピア数が 4 で、ライブラリの `drop DATA elem while health_alive=0` のトレースが出ていました。
- **各案の具体例**:

    ```text
    案 A: p7 だけを直す (porter-bench.cc の run_p7)
      登録の前に「全クライアントが connected、かつサーバーの接続済みピア数がクライアント数以上」を条件変数で待つ (p2 と同じ作り)。
      ライブラリの仕様 (相手が未接続の間の DATA の破棄) は変えない。

    案 B: 案 A に加えて、ライブラリの利用者向けの注意を正本文書に書く
      案 A の修正に加え、porter の利用者向けの文書 (送信の API の説明) に「双方向の通信種別では、自端が CONNECTED になっても、
      相手側はまだ受け付けない場合がある。最初の送信は相手側の接続を確かめてから行う」を加える。

    案 C: ライブラリを直す (未接続の間の DATA を破棄しない、または送信側が相手の接続を待つ)
      p7 を含むすべての利用者で破棄が起きなくなる。ライブラリの仕様と通信の手順の変更で、
      最終仕様の範囲を超えるため、別の案件として検討する (この案件では残課題に記録する)。
    ```

    - 案 A は、変更が `porter-bench.cc` の 1 関数で済みます。同じ形で送るほかの利用者の問題は残ります。
    - 案 B は、案 A に文書の追記を加えます。ライブラリの動作は変わりませんが、利用者が同じ誤りを避けられます。
    - 案 C は、根本から直りますが、ライブラリの仕様と互換性の検討が要ります。

**Answer**

選択方式: 単一選択

- [ ] A: p7 だけを直す。
- [ ] B: (推奨) p7 を直し、利用者向けの注意を正本文書に書く。ライブラリの変更は残課題として別の案件で検討する。
- [x] C: ライブラリを直す (別の案件として起こし、この案件では残課題に記録する)。
- [ ] D: その他
- [ ] X: 意図不明 (詳細な質問内容に再生成すること)

その他の回答 / 補足: 自端の CONNECTED になる条件に不足があるととらえることができる。優先度高で次回の優先検討事項とすべきだろう。

回答者: Tetsuo Honda  
回答日時: 2026-12-08 05:35:20 JST

**Assessment**

選択は C です (推奨は B)。p7 の登録の破棄は、この案件ではライブラリも p7 も直さず、ライブラリの修正を別の案件として残課題に記録します。補足の「自端の CONNECTED になる条件に不足がある」は、案 C の「送信側が相手の接続を待つ」の方向と一致し、Context の原因 (クライアントがサーバー側のピアより 1 往復早く CONNECTED になる) とも矛盾しません。残課題 BL-004 を、優先度を高にし、次の案件で最優先に検討する課題として書き直します。p7 は修正しないため、計測の反復での p7 の失敗 (15% から 20%) は、ライブラリの修正まで残ります。未解決事項はなく、解決済みとします。

**History**

- 2026-12-08 05:35: 回答 (C、補足あり)。解決済み。

**Recommendation**

推奨: B  
優先した基準: この案件の範囲 (計測と診断の改善) に収めつつ、同じ誤りの再発を防ぐことを優先しました。  
理由: 破棄は公開ヘッダーに記載された仕様どおりの動作で、p7 の待ち方の誤りが直接の原因です。p7 の修正で計測の失敗はなくなります。ただし、自端が CONNECTED になった直後に送ると失われる場合があることは、利用者が気付きにくい性質のため、正本文書に注意を残す価値があります。ライブラリの変更 (案 C) は通信の手順に関わるため、この案件の中では行わず、残課題として別に判断するのが適切と考えます。

**Related**

[Q-005](#q-005-p7-の失敗への対処の範囲)
