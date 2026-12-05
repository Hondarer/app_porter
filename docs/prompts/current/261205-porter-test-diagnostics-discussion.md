<!--
生成元: agree-before-implement スキル
文書種別: 検討用 Markdown (discussion)
最終更新日時: 2026-12-05 09:12:30 JST
最終更新エージェント: claude code (Fable 5.2) / セッション ID: session_01KJc53R2XfgT46ezF35ydEq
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

[Q-002](#q-002-命名の規則の明記)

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

[Q-001](#q-001-命名を直す範囲)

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
