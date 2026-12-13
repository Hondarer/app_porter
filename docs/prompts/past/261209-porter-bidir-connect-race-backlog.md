<!--
生成元: agree-before-implement スキル
文書種別: 残課題一覧 (backlog)
最終更新日時: 2026-12-11 17:36:37 JST
最終更新エージェント: claude code (Opus 5.5、セッション c-mod-main-wsl)
稼働 OS: Linux (WSL)
上流文書: `261209-porter-bidir-connect-race-overview.md` (全体管理文書)、`261209-porter-bidir-connect-race-design.md` (最終仕様)、`261209-porter-bidir-connect-race-discussion.md` (検討用 Markdown)、`261209-porter-bidir-connect-race-lightadr.md` (簡易 ADR)。いずれも削除されている場合があります。
下流文書: この残課題一覧を対策する継続作業が開始された場合は、その全体管理文書・検討用 Markdown・最終仕様・残課題一覧のパスを追記します。未作成の場合や、削除されている場合があります。 推進計画 (261211-remaining-backlog-plan): `../../../../general/docs/prompts/current/261211-remaining-backlog-plan-overview.md` (全体管理文書)、`../../../../general/docs/prompts/current/261211-remaining-backlog-plan-design.md` (最終仕様)。 継続案件 P01 (BL-001): `../../../../../framework/testfw/docs/prompts/current/261211-testfw-signature-memory-overview.md` (全体管理文書)、`../../../../../framework/testfw/docs/prompts/current/261211-testfw-signature-memory-discussion.md` (検討用 Markdown)。 `../../../../../framework/testfw/docs/prompts/current/261211-testfw-signature-memory-design.md` (最終仕様)。
再開手順: このファイルを開いたエージェントは、作業の前に agree-before-implement スキルを読み込んでください。「整理状態」が「随時追記中」であれば、案件の作業中です。気付いた事項を追記し、第 3 ゲートの前に文書を再構築して整理します。上流文書が存在する場合は、各課題の背景と見送りの判断を上流文書で確認します。存在しない場合は、この文書を単体の残課題一覧として扱います。このファイルの残課題を参照して新たな成果物の作成または更新を始めるときは、元案件の再開とは別の作業として扱います。その開始には agree-before-implement を原則として使い、新しい全体管理文書と検討用 Markdown から開始してください。継続作業によってこのファイルの残課題を対策する場合は、このファイルや各項目の記載を削除することなく、継続作業の開始時 (全体管理文書と検討用 Markdown の作成時) から検討・設計・実装・整理の各段階において、このファイルのメタ情報、各項目の状態、および経緯と対処を随時更新することを原則とします。また、フェーズ分けした対策で対処できていない項目がある場合は、当該継続作業の backlog にも必ず転記し、最新作業の backlog を見れば残件が把握できるようにしてください。最終更新エージェントのセッション情報や稼働 OS・最終更新日時が参照可能であれば再開時のコンテキストや環境差分の把握に利用し、別エージェントや別環境・別 OS からの引き継ぎ、担当変更によりセッションが見つからない場合も異常とせず、文書の記載から継続してください。
-->

# 261209 双方向の接続確立の競合 残課題一覧

## 案件の識別

案件名: `261209-porter-bidir-connect-race`  
作成日: `2026-12-09`  
整理状態: 整理済み

この文書は、見送る決定がなされた問題点や、作業中に潜在的な問題や別問題として判明したものの、今回は対策しなかった最終的な残渣 (残課題) を記録したものです。作業期間中は気付いた時点で随時追記し、設計および実装・検証作業がすべて完了した後に、再構築して整理しています。当該作業中に解消した問題や、仕様・制約として容認した問題点は整理時に除外しています。後続の継続作業でこの文書の残課題を対策する場合は、このファイルや記載を削除せず、継続作業の開始時から進行に応じて各項目の状態および経緯と対処を随時更新します。また、フェーズ分けした対策で未対処の項目がある場合は、最新作業の backlog にも転記します。各項目はチケット管理システム (GitHub Issues、Jira など) への起票にそのまま利用できる詳細度・具体性で記載されています。

## 残課題一覧

| 課題 ID | 題名 | 区分 | 優先度 / 影響度 | 状態 |
| --- | --- | --- | --- | --- |
| BL-001 | testfw の入力の署名がライブラリを丸ごとメモリへ読む | 作業中摘出 | 高 | 対応済み (継続案件 261211-testfw-signature-memory) |

## BL-001 testfw の入力の署名がライブラリを丸ごとメモリへ読む

### 概要と問題点

- **現状の事象**:
    - `framework/testfw/bin_internal/compute_test_signature.sh` は、テストの実行の省略判定と、テストのビルド時の入力の記録のために、入力ファイルの MD5 を Python で計算します。
    - その際、`hashlib.md5(f.read())` でファイル全体を一度にメモリへ読み込みます。
    - 入力には、テストがリンクする mock のライブラリ (`MAKEFW_TEST_LIBS` から求める `TEST_LIBRARY_FILES`) が含まれます。2026-12-09 の時点の Linux では、大きさは次のとおりです。
        - `app/cplat/test/lib/libmock_cplat.a`: 約 2.8 GB
        - `app/porter/test/lib/libmock_porter.a`: 約 505 MB
        - `framework/testfw/lib/linux_el8_x64/libmock_libc.a`: 約 282 MB
        - `app/openssl/test/lib/libmock_openssl.a`: 約 259 MB
    - porter のテスト全体 (`app/porter/test`) を並列の make でビルドしてテストした際、この Python のプロセスが 1 つあたり約 2.7 GB の常駐メモリを使い、5 つが同時に動いていました。WSL の使用量が急増し、Windows 側のメモリが危険水域 (128 GB 中 98 GB 使用) に達しました。
- **本来あるべき姿**: 入力ファイルの大きさに関係なく、署名の計算が使うメモリは一定の小さい量に収まる。並列の make でも、メモリの使用量がライブラリの大きさと並列数の積で増えない。

### 経緯と見送り理由

- **摘出契機**: 2026-12-09、この案件の作業 4.5 (Linux の局所テスト) の実行中に、ユーザーから Windows 側のメモリの逼迫の報告を受けて調べた際に発見しました。
- **今回の見送り理由**: testfw (framework) の変更であり、この案件 (porter の双方向の接続確立) の範囲外です。ユーザーの指示により、この案件とは別の残課題として記録しました。
- **継続作業での経緯と対処**: (未着手) 2026-12-11: 推進計画 (261211-remaining-backlog-plan) の案件 P01 に割り当てました (状態: 未着手)。 2026-12-11: 推進計画の案件 P01 として継続案件 `261211-testfw-signature-memory` (全体管理文書 `../../../../../framework/testfw/docs/prompts/current/261211-testfw-signature-memory-overview.md`) で検討を開始しました。着手前の調査を終え、確認項目 Q-001 から Q-007 の回答待ちです (状態: 検討中)。 2026-12-11: 継続案件 `261211-testfw-signature-memory` の最終仕様 (`../../../../../framework/testfw/docs/prompts/current/261211-testfw-signature-memory-design.md`) を作成しました。最終仕様の承認待ちです (状態: 対応中)。 2026-12-11: `compute_test_signature.sh` を 1 MiB ごとのブロック読みに変更しました。abortTest の入力で最大の常駐メモリは 2,808,848 KB から 21,212 KB になり、各入力の MD5 は変わりません。`test_build_input_signature.py` は 8 件成功しました (状態: 対応済み。コミットと成果物の承認は継続案件で行います)。

### 影響範囲とリスク

- **影響対象**:
    - `framework/testfw/bin_internal/compute_test_signature.sh` を使うすべての C/C++ のテスト ディレクトリ (`exec_test_c_cpp.sh` の `test.stamp` の署名と、makefw の `makesrc_c_cpp.mk` がリンク後に記録する `obj/build_input.signature`)。
    - 大きな mock のライブラリをリンクするテスト (`libmock_cplat.a` を使う cplat、porter など) で特に大きく、Linux と Windows の双方に及びます。
- **放置した場合のリスク**:
    - 並列の make (`-j`) で全体テストや app 単位のテストを実行すると、メモリを使い切り、OOM によるプロセスの強制終了、スワップによる大幅な遅延、WSL の場合は Windows 側の操作の停滞が起きます。
    - CI のランナーでメモリが不足し、テストが一過性に失敗する原因になり得ます。
    - mock のライブラリは機能の追加に伴って大きくなるため、問題は時間とともに悪化します。

### 推奨される対応策

- **恒久対応案**:
    - ハッシュの計算を、固定の大きさ (例: 1 MiB) のブロックごとに `update` する形にします。Python 3.11 以降であれば `hashlib.file_digest(f, "md5")` も使えますが、CI のコンテナー (Oracle Linux 8 系) と Windows の Python の版で使えるかを確かめてから選びます。

        ```python
        h = hashlib.md5()
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
        ```

    - 出力 (署名の文字列) は変わらないため、既存の `test.stamp` と `obj/build_input.signature` との互換は保たれます。
    - あわせて検討する事項です。この恒久対応案の必須の範囲ではありません。
        - 2.8 GB のライブラリを、テスト ディレクトリごとに毎回読むことによる CPU の時間とディスクの I/O。大きさと更新時刻による前段の判定や、同じライブラリの署名の共有で減らせるかを検討します。
        - `libmock_cplat.a` 自体が約 2.8 GB と大きいことの要因 (デバッグ情報の量など) の調査。
- **参考情報**: `framework/testfw/bin_internal/compute_test_signature.sh` の `compute_test_signature` 関数の中の Python (`hashlib.md5(f.read())` の行)
