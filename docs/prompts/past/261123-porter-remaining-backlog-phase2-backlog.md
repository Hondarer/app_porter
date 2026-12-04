<!--
生成元: agree-before-implement スキル
文書種別: 残課題一覧 (backlog)
最終更新日時: 2026-12-02 05:27:36 JST
最終更新エージェント: claude code (Opus 5.5。主セッション session_01KJc53TZjC4n3HNnmdD9bpw から起動したサブエージェント)
稼働 OS: Linux (WSL)
上流文書: `261123-porter-remaining-backlog-phase2-overview.md` (全体管理文書)、`261123-porter-remaining-backlog-phase2-design.md` (最終仕様)、`261123-porter-remaining-backlog-phase2-discussion.md` (検討用 Markdown)、`261123-porter-remaining-backlog-phase2-lightadr.md` (簡易 ADR)。転記元の残課題一覧は、`261123-porter-remaining-backlog-backlog.md` です。いずれも削除されている場合があります。
下流文書: この残課題一覧を対策する継続作業が開始された場合は、その全体管理文書・検討用 Markdown・最終仕様・残課題一覧のパスを追記します。未作成の場合や、削除されている場合があります。BL-002 から BL-008、BL-011 から BL-013、BL-015、BL-016 の移管先 (2026-12-03 の棚卸し): `../current/261203-past-backlog-inventory-backlog.md`。BL-014 の継続作業: 継続案件 `261130-consumable-backlog-items-phase2` (`../../../../general/docs/prompts/current/261130-consumable-backlog-items-phase2-overview.md`、`../../../../general/docs/prompts/current/261130-consumable-backlog-items-phase2-discussion.md`)。 最終仕様: `../../../../general/docs/prompts/current/261130-consumable-backlog-items-phase2-design.md`。
再開手順: このファイルを開いたエージェントは、作業の前に agree-before-implement スキルを読み込んでください。「整理状態」が「随時追記中」であれば、案件の作業中です。気付いた事項を追記し、第 3 ゲートの前に文書を再構築して整理します。上流文書が存在する場合は、各課題の背景と見送りの判断を上流文書で確認します。存在しない場合は、この文書を単体の残課題一覧として扱います。このファイルの残課題を参照して新たな成果物の作成または更新を始めるときは、元案件の再開とは別の作業として扱います。その開始には agree-before-implement を原則として使い、新しい全体管理文書と検討用 Markdown から開始してください。継続作業によってこのファイルの残課題を対策する場合は、このファイルや各項目の記載を削除することなく、継続作業の開始時 (全体管理文書と検討用 Markdown の作成時) から検討・設計・実装・整理の各段階において、このファイルのメタ情報、各項目の状態、および経緯と対処を随時更新することを原則とします。また、フェーズ分けした対策で対処できていない項目がある場合は、当該継続作業の backlog にも必ず転記し、最新作業の backlog を見れば残件が把握できるようにしてください。最終更新エージェントのセッション情報や稼働 OS・最終更新日時が参照可能であれば再開時のコンテキストや環境差分の把握に利用し、別エージェントや別環境・別 OS からの引き継ぎ、担当変更によりセッションが見つからない場合も異常とせず、文書の記載から継続してください。
-->

# 261123 porter 残課題対策 第 2 期 残課題一覧

ファイル名: `261123-porter-remaining-backlog-phase2-backlog.md`

## 案件の識別

案件名: `porter の残課題の対策 (第 2 期)`  
作成日: `2026-11-25`  
整理状態: 整理済み

この文書は、見送る決定がなされた問題点や、作業中に潜在的な問題や別問題として判明したものの、今回は対策しなかった最終的な残渣 (残課題) を記録したものです。作業期間中は気付いた時点で随時追記し、設計および実装・検証作業がすべて完了した後に、再構築して整理しています。当該作業中に解消した問題や、仕様・制約として容認した問題点は整理時に除外しています。後続の継続作業でこの文書の残課題を対策する場合は、このファイルや記載を削除せず、継続作業の開始時から進行に応じて各項目の状態および経緯と対処を随時更新します。また、フェーズ分けした対策で未対処の項目がある場合は、最新作業の backlog にも転記します。各項目はチケット管理システム (GitHub Issues、Jira など) への起票にそのまま利用できる詳細度・具体性で記載されています。

BL-001 から BL-008 は、転記元の残課題一覧の同じ課題 ID の項目を、課題 ID を変えずに転記したものです。

## 残課題一覧

Table: 残課題一覧

| 課題 ID | 題名 | 区分 | 優先度 / 影響度 | 状態 |
| --- | --- | --- | --- | --- |
| BL-001 | TCP 双方向 N:1 通信の実施要否判断と設計・実装 | 過去 backlog からの転記 (`261123-porter-remaining-backlog-backlog.md` の BL-001) | 低 | 完了 (実施しない。2026-12-01 のユーザーの判断) |
| BL-002 | Windows/WSL 相互接続試験のスクリプトの、Windows での実行の確認 | 過去 backlog からの転記 (`261123-porter-remaining-backlog-backlog.md` の BL-002) | 低 | 移管済 (../current/261203-past-backlog-inventory-backlog.md の BL-001) |
| BL-003 | 小さいメッセージと圧縮送信で処理件数が低下し通知遅延が増える | 過去 backlog からの転記 (`261123-porter-remaining-backlog-backlog.md` の BL-003) | 中 | 移管済 (../current/261203-past-backlog-inventory-backlog.md の BL-002) |
| BL-004 | Linux の 5,000 byte・待ち合わせ・1 スレッドの TCP 送信で処理件数が対策前より約 17% 低い | 過去 backlog からの転記 (`261123-porter-remaining-backlog-backlog.md` の BL-004) | 低 | 移管済 (../current/261203-past-backlog-inventory-backlog.md の BL-003) |
| BL-005 | Windows の圧縮送信の処理件数が測定ごとに大きく変わる | 過去 backlog からの転記 (`261123-porter-remaining-backlog-backlog.md` の BL-005) | 低 | 移管済 (../current/261203-past-backlog-inventory-backlog.md の BL-004) |
| BL-006 | multicast の多数の受信者での確認を、複数のホストで行っていない | 過去 backlog からの転記 (`261123-porter-remaining-backlog-backlog.md` の BL-006) | 低 | 移管済 (../current/261203-past-backlog-inventory-backlog.md の BL-005) |
| BL-007 | Windows のビルドで、1 つのディレクトリのソースが多いと、コンパイルのコマンド行が長さの上限を超える | 過去 backlog からの転記 (`261123-porter-remaining-backlog-backlog.md` の BL-007) | 中 | 移管済 (../current/261203-past-backlog-inventory-backlog.md の BL-006) |
| BL-008 | Windows で、N 対 1 の送出上限を有効にすると、処理件数が約 10% 下がる | 過去 backlog からの転記 (`261123-porter-remaining-backlog-backlog.md` の BL-008) | 低 | 移管済 (../current/261203-past-backlog-inventory-backlog.md の BL-007) |
| BL-011 | Windows で、Registered I/O の送信だけに使う専用のソケットによる一括の送信が未検討 | 作業中摘出 | 低 | 移管済 (../current/261203-past-backlog-inventory-backlog.md の BL-008) |
| BL-012 | Windows の一括の送信の性能の基準 (処理件数が上がる) を満たせない | 作業中摘出 | 低 | 移管済 (../current/261203-past-backlog-inventory-backlog.md の BL-009) |
| BL-013 | 暗号化と複数経路の UDP の一括の送信の性能を測っていない | 作業中摘出 | 低 | 移管済 (../current/261203-past-backlog-inventory-backlog.md の BL-010) |
| BL-014 | make test の実行の省略の判定が、テストの実行ファイルの古さを見ず、古い実行ファイルの結果のまま成功と扱うことがある | 作業中摘出 | 中 | 対策済み (継続案件 `261130-consumable-backlog-items-phase2`。testfw c8ed7b7、makefw 693a6b8) |
| BL-015 | Windows の p1 の 1,000 byte の blocking で、target が base より 1.8% 低く出た | 作業中摘出 | 低 | 移管済 (../current/261203-past-backlog-inventory-backlog.md の BL-011) |
| BL-016 | porter-bench の p7 が、p6 や別の p7 の直後に起動すると "[P7] stage=connect_or_register failed" で失敗することがある | 作業中摘出 | 低 | 移管済 (../current/261203-past-backlog-inventory-backlog.md の BL-012) |

## BL-001 TCP 双方向 N:1 通信の実施要否判断と設計・実装

区分: 過去 backlog からの転記 (`261123-porter-remaining-backlog-backlog.md` の BL-001)  
優先度 / 影響度: 低

### 概要と問題点

- **現状の事象**: 採否が未決で、実装はありません。
    公開ヘッダー `app/porter/prod/include/porter/porter_type.h` に将来予定としてコメント アウトされていた `POTR_TYPE_TCP_BIDIR_N1 = 11` は削除済みですが、`app/porter/docs/architecture.md` の `potr_type` 抜粋には将来予定のコメントが残っており、過去の設計記録 `app/porter/docs/prompts/past/tcp-n1-design.md` も保管されています。  
    この通信種別を実施するかどうかの採否判断と、実施する場合の現行アーキテクチャー (`app/cplat` のネットワーク抽象化層や証明書・事前共有鍵認証を含む) に合わせた設計・実装が未着手のまま残っています。
- **本来あるべき姿**: 利用目的と要求元が明確になった段階で実施要否を判断します。
    実施する場合は、複数 SENDER から 1 台の RECEIVER への同時接続管理、RECEIVER から特定 SENDER への送信先 (`peer_id`) の識別、切断時の資源解放と再接続の扱い、公開 API と `potr_type` 列挙値の互換性、および機能仕様 (`app/porter/docs/functional-spec/`) を定義したうえで実装・検証します。  
    実施しない場合は、不要との判断を記録して本課題を完了とし、`app/porter/docs/architecture.md` に残る将来予定コメントもあわせて整理します。

### 経緯と見送り理由

- **摘出契機**: `261123-porter-remaining-backlog-backlog.md` の BL-001 からの転記です。転記元の摘出の契機は次のとおりです。
    `../past/261115-porter-tcp-bidir-n1-backlog.md` の BL-001 からの転記です。  
    `source-comment-cleanup-20261108` において `app/porter/prod/include/porter/porter_type.h` のコメント アウトされた列挙子 `POTR_TYPE_TCP_BIDIR_N1 = 11` を削除した際、将来予定の採否判断を失わないよう BL-025 として残課題へ移管しました。  
    その後、`source-comment-remaining-20261109` で実施要否の判断と対処をともに先送りする合意となり、`261113-source-comment-bl029-backlog.md` の BL-004 へ転記されました。
- **今回の見送り理由**: 継続案件 `261123-porter-remaining-backlog-phase2` で、ユーザーが対策の範囲を BL-010 (UDP で複数のパケットを 1 回の呼び出しで送る) だけにすると決めたためです (簡易 ADR の LADR-001)。
    転記元では、ユーザーが、利用目的と要求が定まるまで保留を続けると決めていました。
- **継続作業での経緯と対処**: 2026-12-01、ユーザーが TCP 双方向 N:1 通信を実施しないと判断し、本課題を完了としました。
    この判断は、案件の文書を作らず、ユーザーとの対話で行いました。  
    契機は、UDP の通信種別の強化を受けて、TCP の通信種別を廃止するかどうかを検討したことです。  
    検討の結果、TCP の通信種別は廃止せず、UDP と TCP の用途を次のとおり分けました。

    - UDP の通信種別は、同一テナント内の閉域網など、利用側が帯域と経路上の機器を管理できる網で、複数の機器が連携する用途に適しています。輻輳制御を行いません。
    - TCP の通信種別は、帯域を共有する回線や広域の回線を通過する、閉域網どうしの拠点間通信に適しています。
    - いずれも通信する双方が porter を使用する必要があり、porter を使用しない相手との相互運用は対象外です。

    TCP の N:1 を実施しない理由は、拠点間通信では相手が構成の時点で確定しており、相手ごとに 1:1 のサービスを定義すれば足りるためです。  
    N:1 の到達範囲は、相手の所在が事前に確定していない場合に選択するものであり、UDP の `unicast_bidir_n1` が担います。  
    TCP の 1:N は、下位の通信が提供できないため、あわせて用意しません。

    この判断に伴い、同日に次の文書とコメントを更新しました。

    - `docs/functional-spec/transport.md`: 「適用範囲外」に、接続を伴う通信種別への一対多および多対一の適用、porter を使用しない相手との相互運用、接続を伴わない通信種別の輻輳制御、中継機器との取り決めを記載しました。「前提と制約」と「選択の指針」に、網の性質による選択の基準を記載しました。
    - `docs/functional-spec/delivery.md`、`docs/functional-spec/message.md`、`docs/functional-spec/security.md`: 輻輳制御を行わないことの帰結、送出の大きさの調整が必要な通信種別、拠点間通信での通信保護の指針を記載しました。
    - `docs/README.md`: 「特徴」の後に「通信種別の用途」の節を設け、UDP と TCP の通信種別の用途を記載しました。`docs/README.md` の「目的別の入口」から、`prompts/past/tcp-n1-design.md` へのリンクを外しました。
    - `docs/architecture.md`: `potr_type` の抜粋から、将来予定のコメント (`POTR_TYPE_TCP_BIDIR_N1 = 11`) を削除しました。
    - `prod/include/porter/porter_type.h`: `potr_type` の Doxygen コメントに、用途と、TCP が 1:N と N:1 を提供しないことを記載しました。

    過去の設計記録 `tcp-n1-design.md` は、採用しない設計であるため、ユーザーの指示で同日に削除しました。この文書とほかの過去の記録に残る同ファイルへの参照は、削除前の記載です。  
    経路上の機器 (アドレスの変換を行う機器、SSH のポート転送など) を通過する構成と、損失や遅延がある回線での検証は行っていません。  
    文書には、通過のしやすさを TCP の性質として記載し、検証済みの保証としては記載していません。  
    用途の記載は、利用できる網を限定せず、それぞれの通信種別が適している網を示す言い回し (「適しています」) にしています。

### 影響範囲とリスク

- **影響対象**: `app/porter/prod/include/porter/porter_type.h` の公開通信種別 (`potr_type`)、TCP の接続・送受信・ヘルス チェック処理、`app/porter/docs/functional-spec/`、`app/porter/docs/api.md`、`app/porter/docs/architecture.md`。
- **放置した場合のリスク**: 機能が存在しないこと自体による既存機能への不具合はありません。
    ただし、利用目的や設計が固まらないまま列挙子だけを復活させると、利用者が実装済みと誤認するおそれがあります。

### 推奨される対応策

- **恒久対応案**: 利用目的、要求元、接続関係、送信先の識別方法、切断時の扱い、公開 API と列挙値の互換性、認証方式 (PSK / 証明書) との組み合わせ、および Linux と Windows 双方での検証方法を `agree-before-implement` スキルによる検討用 Markdown で合意してから設計・実装します。
    なお、過去の設計記録 `../past/tcp-n1-design.md` は通信のプラットフォーム抽象化層が `app/cplat` の `net` カテゴリへ移行する前の履歴文書であるため、そのまま適用せず現行の `cplat` API と `porter` 内部構造に合わせて再設計します。
- **参考情報**: `../../../../general/docs/prompts/past/261113-source-comment-bl029-backlog.md` の BL-004、`../../../../general/docs/prompts/past/261109-source-comment-remaining-backlog.md` の BL-025、`../past/tcp-n1-design.md`、`../../architecture.md`。

## BL-002 Windows/WSL 相互接続試験のスクリプトの、Windows での実行の確認

区分: 過去 backlog からの転記 (`261123-porter-remaining-backlog-backlog.md` の BL-002)  
優先度 / 影響度: 低

### 概要と問題点

- **現状の事象**: `bin/interop_matrix.py`、`bin_test/test_interop_matrix.py`、`docs/interop-test.md` は収録済みです。
    収録したスクリプトを Windows で実行した記録は、確認できていません。  
    転記元では、Windows/WSL 相互接続 12 組み合わせの試験スクリプト `interop_matrix.py`、生成した設定 24 個、組み合わせごとのログを、一時領域 `C:\Users\tetsuo\AppData\Local\Temp\porter-interop-20261118` に置いていました。  
    旧スクリプトには、Windows `172.28.208.1`、WSL `172.28.209.184`、ディストリビューション名 `OracleLinux8-Dev`、リポジトリの絶対パスが直接書かれていました。  
    現在の残件は、収録済みのスクリプトの Windows での実行の確認です。
- **本来あるべき姿**: 同じ試験を、別の時点や別の環境で、同じ手順でやり直せることです。

### 経緯と見送り理由

- **摘出契機**: `261123-porter-remaining-backlog-backlog.md` の BL-002 からの転記です。転記元の摘出の契機は次のとおりです。
    `../past/261115-porter-multicast-src-contract-backlog.md` の BL-005 からの転記です。  
    転記元の案件の受入試験で摘出しました。  
    スクリプトは、前回 (2026-11-15) の試験で使われた一時領域のスクリプトを直して使いました。
- **今回の見送り理由**: 継続案件 `261123-porter-remaining-backlog-phase2` で、ユーザーが対策の範囲を BL-010 (UDP で複数のパケットを 1 回の呼び出しで送る) だけにすると決めたためです (簡易 ADR の LADR-001)。
- **継続作業での経緯と対処**: なし。

### 影響範囲とリスク

- **影響対象**: porter の別ホスト間の相互接続の確認 (CI では確認できない範囲)。
- **放置した場合のリスク**: 収録済みのスクリプトを Windows で実行できることが確認されないままになります。
    receiver の出力のトークンや、未接続で拒否された送信の送り直しによる判定が、過去の試験と同じ条件で再現できるかも未確認のままになります。

### 推奨される対応策

- **恒久対応案**: 収録済みの `app/porter/bin/interop_matrix.py` を、`app/porter/docs/interop-test.md` の手順に従って Windows のセッションで実行し、相互接続 12 組み合わせの結果を記録します。
    アドレス、ディストリビューション名、WSL 側のリポジトリのパスを与える方法と、receiver の出力のトークン、未接続で拒否された送信の送り直しによる判定を確認します。
- **参考情報**: 一時領域の `interop_matrix.py` (使い方: `python interop_matrix.py <WSL 側のリポジトリの絶対パス> [認証/種別 ...]`)。
    現在の収録先は、`app/porter/bin/interop_matrix.py`、`app/porter/bin_test/test_interop_matrix.py`、`app/porter/docs/interop-test.md` です。  
    転記元にある一時領域の喪失と再作成の懸念は、収録済みという現状に置き換えます。

## BL-003 小さいメッセージと圧縮送信で処理件数が低下し通知遅延が増える

区分: 過去 backlog からの転記 (`261123-porter-remaining-backlog-backlog.md` の BL-003)  
優先度 / 影響度: 中

### 概要と問題点

- **現状の事象**: ハンドル寿命管理の改修の前に比べて、64 byte、圧縮・4 スレッド、N:1 の返信の条件で、処理件数が下がっています。
    元の条件で戻ったことを示す測定は、ありません。

    転記元にある 2026-11-15 の測定 (5 回の中央値) では、ハンドル寿命管理の改修前の版に比べて、次の条件で処理件数が下がり、通知遅延が増えました。

    - UDP 64 byte・通常・1 スレッド: 処理件数 Windows -34.5%、Linux -23.6%
    - UDP 64 byte・圧縮・4 スレッド: 処理件数 Windows -26.5%、Linux -60.8%。通知遅延の p99 は約 8 倍
    - TCP 圧縮・4 スレッド: 処理件数 Windows -72.3% (64 byte)、-61.4% (5,000 byte)
    - Linux の N:1 返信 (外部スレッド、64 byte): 往復時間 約 1.5 倍、処理件数 -31.3%
- **本来あるべき姿**: 未確定です。
    安全性と公開契約を維持したまま減らせる追加のコストがあるかを特定し、許容するか改善するかを判断する必要があります。

### 経緯と見送り理由

- **摘出契機**: `261123-porter-remaining-backlog-backlog.md` の BL-003 からの転記です。転記元の摘出の契機は次のとおりです。
    `../past/261117-porter-transport-performance-redo-backlog.md` の BL-001 からの転記です。  
    `../past/261115-porter-reject-recovery-backlog.md` の BL-002 からの引き継ぎです。
- **今回の見送り理由**: 継続案件 `261123-porter-remaining-backlog-phase2` で、ユーザーが対策の範囲を BL-010 (UDP で複数のパケットを 1 回の呼び出しで送る) だけにすると決めたためです (簡易 ADR の LADR-001)。
    転記元の案件の計測で分かったことは、「参考情報」に記載しています。
- **継続作業での経緯と対処**: なし。

### 影響範囲とリスク

- **影響対象**: 非ブロッキング送信の処理件数と通知遅延。
    特に、圧縮を指定した複数スレッドの送信。
- **放置した場合のリスク**: 小さいメッセージを高頻度で送る用途や、圧縮を多用する用途で、改修前より処理能力が下がります。

### 推奨される対応策

- **恒久対応案**: 圧縮・4 スレッドの条件でプロファイルを取り、通知スレッドの起床、通知キューへの受け渡し、圧縮と展開の各段階の時間とロックの競合を測ります。
    主因を特定してから、改善案と安全性への影響を比べます。  
    TCP の条件は、転記元の案件の変更 (`TCP_NODELAY` とまとめ送り) で数値が変わったため、基準を測り直してください。
- **参考情報**: `../past/261115-porter-reject-recovery-backlog.md` の BL-002 (旧案件での調査の経緯を含む)。
    転記元の測定プログラムと結果の保存先は、`C:\Users\tetsuo\AppData\Local\Temp\porter-transport-perf-redo-20261117` です。  
    TCP の基準は、`TCP_NODELAY` とまとめ送りの変更を含めて測り直す必要があります。

    この案件では、1 対 1 の片方向の UDP の送信側で、DATA パケットを送出するたびにヘルス チェックのスレッドを起こす処理を、`prod/libsrc/porter/thread/potr_send_thread.c` の `flush_packed()` から外しました。  
    Linux (WSL)、ループバック、送信スレッド 1 つで、変更の前の版、変更の後の版、`tcp` を交互に 3 回測り、各回 5 測定の中央値の、さらに 3 回の中央値で比較しました。  
    `unicast` の 1,000 byte・送信の指定なしは、85,581 から 147,801 件/秒になりました。  
    64 byte・送信の指定なしは、136,481 と 135,797 件/秒で、変化はありませんでした。  
    `multicast` (`p6`、受信者 3) も同じ起床を行っており、既定の引数で前後を交互に 2 回測った結果は、19,170 と 18,507 件/秒から、87,221 と 93,300 件/秒へ、約 19,000 から約 90,000 件/秒になりました。  
    これらは、この案件の起床を外す変更の前後の比較です。  
    本項目の元の条件である、ハンドル寿命管理の改修の前との比較は、測り直していません。  
    記録は `261123-porter-remaining-backlog-overview.md` の「反映と検証の記録」にあります。

## BL-004 Linux の 5,000 byte・待ち合わせ・1 スレッドの TCP 送信で処理件数が対策前より約 17% 低い

区分: 過去 backlog からの転記 (`261123-porter-remaining-backlog-backlog.md` の BL-004)  
優先度 / 影響度: 低

### 概要と問題点

- **現状の事象**: ユーザーが既知の特性として残すと決めた項目です。
    Linux (WSL) のループバックで、5,000 byte のメッセージをブロッキング送信・1 スレッドで送る条件の処理件数が、`TCP_NODELAY` を有効にする前の 14,455 件/秒 から 11,953 件/秒 へ 17.3% 下がりました (5 回の中央値。5 回の最小どうしでは 20.3%)。  
    同じ条件の通知遅延は短くなっています (p50 が 556.7 µs から 96.2 µs)。
- **本来あるべき姿**: 未確定です。
    対策前は、OS が複数のメッセージをまとめて送り出すことで処理件数が高かったという見方がありますが、推測で未検証です。

### 経緯と見送り理由

- **摘出契機**: `261123-porter-remaining-backlog-backlog.md` の BL-004 からの転記です。転記元の摘出の契機は次のとおりです。
    `../past/261117-porter-transport-performance-redo-backlog.md` の BL-002 からの転記です。  
    転記元の案件の性能の測定 (2026-11-17) で確認しました。
- **今回の見送り理由**: 継続案件 `261123-porter-remaining-backlog-phase2` で、ユーザーが対策の範囲を BL-010 (UDP で複数のパケットを 1 回の呼び出しで送る) だけにすると決めたためです (簡易 ADR の LADR-001)。
    転記元では、ユーザーが既知の特性として残すと決めていました。
- **継続作業での経緯と対処**: なし。

### 影響範囲とリスク

- **影響対象**: Linux で、1 パケットに収まらない大きさのメッセージを、1 スレッドからブロッキング送信で連続して送る用途。
- **放置した場合のリスク**: この用途の処理件数が、対策前より約 17% 低いままになります。
    転記元の測定では、4 スレッドの条件は、対策前を 12.2% 上回りました。

### 推奨される対応策

- **恒久対応案**: 1 メッセージあたりのセグメント数 (対策前 0.25、対策後 0.5〜0.9) と、送信の呼び出しから完了の通知までの時間の内訳を測り、差の原因を確かめます。
    原因が OS のまとめ送りの有無である場合は、処理件数と遅延のどちらを優先するかの判断が必要です。
- **参考情報**: `prod/libsrc/porter/thread/potr_send_thread.c` の `tcp_flush_packets()`。
    転記元では、待ち合わせ・1 スレッドでは送信キューに同時に 1 メッセージしか入らず、待ち時間を足さずにまとめる方法がないことから、ユーザーが既知の特性として残すと決めました (`../past/261117-porter-transport-performance-redo-discussion.md` の Q-007 A)。  
    測定プログラムと結果の保存先は、`C:\Users\tetsuo\AppData\Local\Temp\porter-transport-perf-redo-20261117` です。

## BL-005 Windows の圧縮送信の処理件数が測定ごとに大きく変わる

区分: 過去 backlog からの転記 (`261123-porter-remaining-backlog-backlog.md` の BL-005)  
優先度 / 影響度: 低

### 概要と問題点

- **現状の事象**: Windows の TCP の圧縮の条件で、同じ版でも測定ごとに処理件数の中央値が大きく変わります。
    たとえば、64 byte・圧縮・4 スレッドの対策前の版は、2 回の測定で 39,992 件/秒 と 113,603 件/秒 でした。  
    この条件では、版の差と測定の変動を区別できません。
- **本来あるべき姿**: 同じ版の測定が、版の比較に使える程度に再現することです。

### 経緯と見送り理由

- **摘出契機**: `261123-porter-remaining-backlog-backlog.md` の BL-005 からの転記です。転記元の摘出の契機は次のとおりです。
    `../past/261117-porter-transport-performance-redo-backlog.md` の BL-003 からの転記です。  
    転記元の案件の Windows の測定 (2026-11-17) で確認しました。
- **今回の見送り理由**: 継続案件 `261123-porter-remaining-backlog-phase2` で、ユーザーが対策の範囲を BL-010 (UDP で複数のパケットを 1 回の呼び出しで送る) だけにすると決めたためです (簡易 ADR の LADR-001)。
- **継続作業での経緯と対処**: なし。

### 影響範囲とリスク

- **影響対象**: Windows の圧縮送信の性能の評価。
- **放置した場合のリスク**: BL-003 の調査で、改善の効果を判定できません。

### 推奨される対応策

- **恒久対応案**: BL-003 の調査の最初に、同じ版を繰り返し測って変動の幅と要因 (実行の順序、スレッドの配置、測定時間) を確かめ、測定の方法を決めます。
- **参考情報**: `../past/261117-porter-transport-performance-redo-discussion.md` の「Windows の結果」と「未解決の事項」。
    測定プログラムと結果の保存先は、`C:\Users\tetsuo\AppData\Local\Temp\porter-transport-perf-redo-20261117` です。

## BL-006 multicast の多数の受信者での確認を、複数のホストで行っていない

区分: 過去 backlog からの転記 (`261123-porter-remaining-backlog-backlog.md` の BL-006)  
優先度 / 影響度: 低

### 概要と問題点

- **現状の事象**: 同じホストの 16 個と 32 個の受信者では確認済みです。
    複数のホストでは確認していません。  
    同じホストでは、CPU の取り合いで、受信者の遅れ方が実機と変わります。
- **本来あるべき姿**: 複数のホストの多数の受信者で、猶予時間、除外する数の上限、予算の既定値が妥当であることを確認します。

### 経緯と見送り理由

- **摘出契機**: `261123-porter-remaining-backlog-backlog.md` の BL-006 からの転記です。転記元の摘出の契機は次のとおりです。
    `../past/261121-porter-flow-control-refine-backlog.md` の BL-002 からの転記です。  
    転記元の案件の前提検討時に見送りました (`../past/261121-porter-flow-control-refine-discussion.md` の Q-013。転記元が対策した残課題一覧の BL-008 からの継続)。
- **今回の見送り理由**: 継続案件 `261123-porter-remaining-backlog-phase2` で、ユーザーが対策の範囲を BL-010 (UDP で複数のパケットを 1 回の呼び出しで送る) だけにすると決めたためです (簡易 ADR の LADR-001)。
    転記元では、複数のホストの環境が必要なため見送っていました。
- **継続作業での経緯と対処**: なし。

### 影響範囲とリスク

- **影響対象**: `multicast` と `broadcast` の既定の構成。
- **放置した場合のリスク**: 実機の多数の受信者で、既定値が適さない可能性があります。

### 推奨される対応策

- **恒久対応案**: 複数のホスト (またはコンテナーとネットワークの遅延の模擬) で、転記元の最終仕様の受入条件 5 と 6 と同じ確認を行い、既定値を見直します。
- **参考情報**: `../past/261121-porter-flow-control-refine-design.md` の「既定値の根拠と確認」と受入条件 5、6。

## BL-007 Windows のビルドで、1 つのディレクトリのソースが多いと、コンパイルのコマンド行が長さの上限を超える

区分: 過去 backlog からの転記 (`261123-porter-remaining-backlog-backlog.md` の BL-007)  
優先度 / 影響度: 中

### 概要と問題点

- **現状の事象**: porter は mock をサブディレクトリへ分けて回避しています。
    `framework/makefw/makefiles/_msvc_compile.mk` は、ソースを 32 本・8,000 文字ごとに分けてコンパイラへ渡しますが、分ける前の一覧の全体を、シェルのコマンド行 (`srcs="$(4)"`) に展開します (2026-11-23 に確認)。  
    過去の失敗が、どの段階の上限によるものかは、記録からは確定できません。

    転記元では、2026-11-22 の Windows (MSVC) の確認で、`app/porter/test/libsrc/mock_porter` の直下の `.cc` が 148 個から 158 個に増え、コマンド行が 8,388 文字になった時点で、`unexpected EOF while looking for matching ')'` によりビルドが失敗したと記録しています。  
    Windows のコマンド プロセッサの上限は 8,191 文字と記載されていますが、現在の分割処理を踏まえると、過去の失敗がこの上限によるものかは確定できません。  
    Linux では起きなかったとの記録です。
- **本来あるべき姿**: ソースの数によらず、Windows でビルドできること。
    上限を超える場合に、原因が分かるエラーになること。

### 経緯と見送り理由

- **摘出契機**: `261123-porter-remaining-backlog-backlog.md` の BL-007 からの転記です。転記元の摘出の契機は次のとおりです。
    `../past/261121-porter-flow-control-refine-backlog.md` の BL-003 からの転記です。  
    作業中の気付き (2026-11-22。Windows のセッションでの、作業用のブランチの MSVC のビルドの確認で判明)。
- **今回の見送り理由**: 継続案件 `261123-porter-remaining-backlog-phase2` で、ユーザーが対策の範囲を BL-010 (UDP で複数のパケットを 1 回の呼び出しで送る) だけにすると決めたためです (簡易 ADR の LADR-001)。
- **継続作業での経緯と対処**: なし。

### 影響範囲とリスク

- **影響対象**: 1 つのディレクトリに多数のソースを置く、すべての app (ライブラリ、mock のライブラリ)。
    Windows のビルドだけに影響します。
- **放置した場合のリスク**: ソースを追加した時点で、Windows のビルドだけが失敗します。
    Linux の確認では見つからず、CI の Windows のジョブ、または Windows の利用者の環境で、初めて分かります。  
    回避 (サブディレクトリへの分割) は、ディレクトリごとに、余裕を見ながら行う必要があります。

### 推奨される対応策

- **恒久対応案**: Windows (MSVC) で、ソースの一覧をシェルへ渡す段階と、コンパイラへ渡す段階を分けて、どの段階の長さの上限に達するかを確認します。
    `_msvc_compile.mk` が、分割前の一覧の全体をシェルのコマンド行に展開せず、応答ファイル (`@file`) などでコンパイラへ渡す方法を検討します。  
    または、実行前に長さを検査し、上限を超える場合に、原因と対処 (サブディレクトリへの分割) を示すエラーにします。
- **暫定対応案**: ソースが多いディレクトリを、サブディレクトリ走査方式 (`framework/makefw/docs/subfolder-compilation.md`) で分けます。
- **参考情報**: `app/porter/test/libsrc/mock_porter` の、分割の前の直下の `.cc` は 158 個、コマンド行は 8,388 文字。
    転記元の案件で、フロー制御の mock とスレッドの mock をサブディレクトリへ分け、直下は 106 個、6,208 文字になりました (余裕 1,983 文字。mock をあと約 30 個足すと、再び上限に届くという当時の見積もりです)。

## BL-008 Windows で、N 対 1 の送出上限を有効にすると、処理件数が約 10% 下がる

区分: 過去 backlog からの転記 (`261123-porter-remaining-backlog-backlog.md` の BL-008)  
優先度 / 影響度: 低

### 概要と問題点

- **現状の事象**: Windows の `porter-bench` の `p2` (N 対 1 サーバー、クライアント 4、64 byte、10,000 件) で、OS の受信バッファーに基づく送出上限を有効にすると、無効の場合に比べて、処理件数が約 10% 下がります (15 回の中央値で 80,052 と 89,075 件/秒)。
    Linux の同じ条件では、差は約 3% です。  
    Windows の受信バッファーは 4 MiB (幅 834 パケット) で、順番の許可にはなっていません。  
    欠落と切断はありません。
- **本来あるべき姿**: 送出上限の有無の差が、5% 以内であること (転記元の案件の受入条件 7 の基準)。

### 経緯と見送り理由

- **摘出契機**: `261123-porter-remaining-backlog-backlog.md` の BL-008 からの転記です。転記元の摘出の契機は次のとおりです。
    `../past/261121-porter-flow-control-refine-backlog.md` の BL-005 からの転記です。  
    作業中の気付き (2026-11-23。受入条件 11 の Windows での測定)。
- **今回の見送り理由**: 継続案件 `261123-porter-remaining-backlog-phase2` で、ユーザーが対策の範囲を BL-010 (UDP で複数のパケットを 1 回の呼び出しで送る) だけにすると決めたためです (簡易 ADR の LADR-001)。
- **継続作業での経緯と対処**: なし。

### 影響範囲とリスク

- **影響対象**: Windows の `unicast_bidir_n1`。
- **放置した場合のリスク**: Windows の N 対 1 サーバーで、処理件数が 1 割ほど低くなります。

### 推奨される対応策

- **恒久対応案**: Windows で、送出上限の有効と無効の差の内訳 (フロー制御パケットの数、ロックの待ち、送出可否の確認の時間) を計測し、原因を特定します。
    Linux で効果があった対策 (送出可否の記録) が、Windows で働いているかも確かめます。
- **参考情報**: コマンドは `porter-bench --cond p2 --bytes 64 --count 10000 --warmup 1000 --clients 4 --reply-mode ext --inflight 16 --receive-buffer-limit on|off --config window_size=64`。

## BL-011 Windows で、Registered I/O の送信だけに使う専用のソケットによる一括の送信が未検討

区分: 作業中摘出  
優先度 / 影響度: 低

### 概要と問題点

- **現状の事象**: Windows の UDP の一括の送信は、`sendto` の繰り返しです。Registered I/O (RIO) のソケット (`WSA_FLAG_REGISTERED_IO` 付き) では、`WSAEventSelect()`、`sendto`、`recvfrom`、`select` が `WSAENOTSOCK` で失敗するため、porter が受信と制御パケットの送信に使うソケットを RIO にできません。
- **本来あるべき姿**: Windows でも、複数のデータグラムを 1 回の起動で送れることが望ましい。RIO の送信だけに使う専用のソケットを、受信用のソケットとは別に作れば、RIO を使える可能性があります。

### 経緯と見送り理由

- **摘出契機**: 継続案件 `261123-porter-remaining-backlog-phase2` の Windows の試作 (2026-11-25) の後に、Windows 側のセッションが代案として示しました (未実施)。
- **今回の見送り理由**: 専用のソケットでは、DATA の送信元のポートが、受信と制御パケットのソケットのポートと分かれます。受信側の相手の識別や、送信元の契約に影響する可能性があり (未確認)、要件の判断が必要です。ユーザーの自走の指示 (決定した最終仕様が実現できない場合は残課題一覧へ送る) に従い、この案件では扱いません。
- **継続作業での経緯と対処**: なし。

### 影響範囲とリスク

- **影響対象**: Windows の porter の UDP の送信の処理件数。`app/cplat` の net カテゴリの Windows の実装。
- **放置した場合のリスク**: Windows の `cplat_socket_watch_sendto_multi()` は `sendto` の繰り返しのままとなり、OS レベルのシステム コール削減は行われません。なお、作業 WBS 4.12 (依頼 18) の Windows の実測では、送信スレッドのまとめ送りにより `p1` 5,000 byte `blocking` が `base` 13,767 から `target` 16,624 [msg/s] (+20.8 [%])、`target` ÷ `tcp` = 0.83 (`base` ÷ `tcp` = 0.69) となっており、Linux のような 0.5 未満の劣化は確認されていません。

### 推奨される対応策

- **恒久対応案**: Windows でさらなる送信性能の向上が必要になった場合に、専用の送信ソケットの試作で効果を測り、送信元のポートが分かれることの受信側の識別、フロー制御、ヘルス チェック、`multicast` の送信元の契約への影響を検討します。
- **参考情報**: Windows の試作と性能測定の結果は、継続案件の全体管理文書 `261123-porter-remaining-backlog-phase2-overview.md` の「反映と検証の記録」にあります。see: https://learn.microsoft.com/en-us/windows/win32/api/mswsock/nc-mswsock-lpfn_riosendex

## BL-012 Windows の一括の送信の性能の基準 (処理件数が上がる) を満たせない

区分: 作業中摘出  
優先度 / 影響度: 低

### 概要と問題点

- **現状の事象**: ユーザーが決めた Windows の性能の基準 (Q-013) は、「変更の前より、待ち合わせを指定した 5,000 byte の処理件数が、測定の変動の幅を超えて上がり、ほかの条件が下がらない」ことです。Windows の送出の方式は、Registered I/O が使えないため、変更の前と同じ `sendto` の繰り返しになりました。なお、作業 WBS 4.12 (依頼 18) の実測では、送信スレッドのまとめ送りにより `p1` 5,000 byte `blocking` は `base` 13,767 から `target` 16,624 [msg/s] (+20.8 [%]) と変動の幅を超えて向上しましたが、OS レベルの一括送信は未実装 (BL-011) であり、`p1` 1,000 byte `blocking` は条件付きで適合 (BL-015) となっています。
- **本来あるべき姿**: Windows でも OS レベルの一括送信を含めて性能要件を満たすか、または現行の方式における基準の扱いが明確に合意されていること。

### 経緯と見送り理由

- **摘出契機**: 継続案件 `261123-porter-remaining-backlog-phase2` の Windows の試作の結果 (2026-11-25) で、Windows の方式が確定した時点。
- **今回の見送り理由**: 送出の方式が `sendto` の繰り返しのままとなるため、ユーザーの自走の指示に従い、この基準を案件の受入条件から外して残課題一覧へ送り、この案件での Windows の受入は「処理件数が下がらないこと」の確認としました (簡易 ADR の LADR-009)。
- **継続作業での経緯と対処**: なし。

### 影響範囲とリスク

- **影響対象**: Windows の `unicast` ほか UDP の通信種別の、大きいメッセージの送信。
- **放置した場合のリスク**: Windows における OS レベルの一括送信の要否と、Q-013 で定めた性能基準の扱いが未確定のまま残ります。

### 推奨される対応策

- **恒久対応案**: BL-011 の検討の結果で Windows の一括の送信の方式を変えた場合に、この基準で判定します。作業 WBS 4.12 の実測結果 (`p1` 5,000 byte `blocking` で +20.8 [%]、`tcp` 比 0.83) を踏まえ、方式を変えない場合は、この基準を取り下げるかをユーザーが判断します。
- **参考情報**: 継続案件の簡易 ADR の LADR-009、全体管理文書 `261123-porter-remaining-backlog-phase2-overview.md` の「反映と検証の記録」(作業 WBS 4.12: Windows の性能の測定)。

## BL-013 暗号化と複数経路の UDP の一括の送信の性能を測っていない

区分: 作業中摘出  
優先度 / 影響度: 低

### 概要と問題点

- **現状の事象**: UDP の一括の送信は、暗号化と複数経路にも適用します。性能の測定に使う `porter-bench` には、暗号化と複数経路を指定する方法がありません。
- **本来あるべき姿**: 暗号化を指定した構成と、複数経路の構成でも、変更の前より処理件数が下がらないことを測定で確かめること。

### 経緯と見送り理由

- **摘出契機**: 継続案件 `261123-porter-remaining-backlog-phase2` の最終仕様の作成 (2026-11-25) で、受入の確認の方法を決める際に判明しました。
- **今回の見送り理由**: `porter-bench` の拡張は、この案件の範囲の外です。ユーザーの自走の指示に従い、残課題一覧へ送りました。正しさ (通番、封緘、送信ウィンドウ、一部だけ送れた場合) は、この案件の単体テスト (`potrSendThreadUdpBatchTest` の `udp_encrypted_batch_seals_each_packet`、`udp_two_paths_send_same_packets_per_path`) で確かめました。
- **継続作業での経緯と対処**: なし。

### 影響範囲とリスク

- **影響対象**: 暗号化を指定した UDP の通信、複数経路の UDP の通信。
- **放置した場合のリスク**: 暗号化では、パケットごとの封緘の時間が加わり、一括の送信の効果と封緘のバッファーの使い方による影響が、未確認のまま残ります。

### 推奨される対応策

- **恒久対応案**: `porter-bench` に、暗号化 (事前共有鍵) と経路の数を指定する引数を追加し、`p1` で、変更の前と変更の後を比べます。
- **参考情報**: `app/porter/docs/performance-measurement.md`、`app/porter/prod/src/cmd/porter-bench/`。

## BL-014 make test の実行の省略の判定が、テストの実行ファイルの古さを見ず、古い実行ファイルの結果のまま成功と扱うことがある

区分: 作業中摘出  
優先度 / 影響度: 中

### 概要と問題点

- **現状の事象**: `app/porter/test/src/libporter/potrFlowControlTest` で、実行ファイル `bin/potrFlowControlTest` が、テストを足す前の内容で作られたままでした。
    - 実行ファイルの時刻 (2026-11-26 18:53) は、ソース `potrFlowControlTest.cc` の時刻 (18:52) より新しく、`make` は作り直しませんでした。
    - `test.stamp` (19:17) があるため、`make test` は `INFO: Skipping test (dependencies are unchanged and clean)` で実行を省きました。
    - その結果、162 件のまま成功と報告されました。
    - 2026-11-27 にソースの時刻を更新して作り直すと、163 件が登録されました。`make test` は、その後も同じ理由で実行を省きました。
- **推定の原因 (未確認)**: ソースの時刻が、内容の変更を反映していなかったと考えられます (編集の方法による可能性があります)。
    また、省略の判定がソースの状態だけを見ていて、実行ファイルとの対応を確かめていない可能性があります。  
    どちらも推定であり、確かめていません。
- **本来あるべき姿**: 実行ファイルやリンクの入力が最新でない場合に、`make test` が古い実行ファイルの結果のまま成功と扱わず、再ビルドおよび再実行されること。

### 経緯と見送り理由

- **摘出契機**: 継続案件 `261123-porter-remaining-backlog-phase2` において、Windows の検証結果 (163 件) と Linux の記録 (162 件) の差を確認した際 (2026-11-27) に判明しました。
- **今回の見送り理由**: 対策先は `framework/makefw` であり、この案件 (`app/porter` の BL-010 対策) の範囲外のため、残課題一覧へ起票します。
- **継続作業での経緯と対処**:
    - 2026-12-01: 継続案件 `261130-consumable-backlog-items-phase2` (全体管理文書 `../../../../general/docs/prompts/current/261130-consumable-backlog-items-phase2-overview.md`) が、この課題を対象の 1 つとして検討を始めました。ユーザーの許可を受け、この課題の状態を「未着手」から「検討中」へ更新しました。
    - 2026-12-02: 継続案件 `261130-consumable-backlog-items-phase2` の最終仕様がユーザーに承認されました (2026-12-02、対話)。この課題の状態を「検討中」から「対応中」へ更新しました。対策は同案件の最終仕様の作業の単位 U18 で行います。
    - 2026-12-03: 継続案件 `261130-consumable-backlog-items-phase2` の作業の単位 U18 で対策しました。テストの入力の署名の計算を testfw の `compute_test_signature.sh` へ切り出し、テストの実行ファイルのリンクの後に、ビルド時の入力の署名を `obj/build_input.signature` (Windows は `obj/md` など) へ記録します。`make test` は、実行の前に現在の署名と記録を比べ、異なれば作り直します。`test.stamp` の署名には実行ファイルのハッシュを加えました (testfw c8ed7b7、49a2c39、makefw 693a6b8)。ソースの内容を変えて更新時刻を古くした場合に作り直すこと、作り直した実行ファイルでは省略しないことを、`test_build_input_signature.py` で Linux と Windows で確かめました。
    - 2026-12-03: 対策の後、Windows の CI (47019868629) で porter の certificateTest の make test が失敗しました。署名の照合で _test_main のレシピに入力の一覧が 2 回展開され、8,536 文字になり、MSYS の sh.exe が約 8,186 文字で -c の文字列を切り詰めたためです。一覧を環境変数でレシピへ渡すように直し (makefw 1b03060)、ADD_SRCS が多いテストでもレシピが短いことを確かめるテストを加えました (testfw 48a277b)。
    - 2026-12-03: 新しいテスト (testfw 48a277b) が Windows で失敗し、ソースの一覧をレシピの 1 行に展開する makefw のレシピが、ほかにもあることが分かりました。MSVC のコンパイルは失敗し、.gitignore_stamp は .gitignore を作らずにスタンプだけを更新していました。makefw のレシピを棚卸しし、MSVC のコンパイル、.gitignore_stamp、clean の一覧を環境変数またはレシピ行の分割で渡すように直しました (makefw ac815a8)。テストを、コンパイル、.gitignore、テストの実行、clean を確かめるものに広げました (testfw bb286d3)。
    - 2026-12-03: makefw ac815a8 と testfw bb286d3 の修正を Windows で確かめました。新しいテストが成功し、certificateTest の make test が 33 件成功しました。certificateTest の .gitignore は、引き込んだ 53 本をすべて含みます。
    - 2026-12-03: CI 47074586021 (ルート 23ff352d) の Windows のビルドで、string-catalog-sample と struct-meta の生成されるソース (メッセージ表、flex と bison の出力) がコンパイルされず、リンクが失敗しました。makefw ac815a8 の target-specific の export が、前提条件のレシピの環境を作る時点で評価され、ソースの一覧が生成の前に固定されたためです。一覧はレシピの展開時に $(file) でリスト ファイルへ書き、シェルが読むように直しました (makefw 2b646b9)。生成されるソースと 8,192 文字を超える一覧の双方がコンパイルされ、sh へ渡す -c が 8,000 文字未満であることを、Linux で Windows のルールを動かして確かめるテストを加えました (makefw の bin_test/test_msvc_compile_sources.py。ac815a8 と、その前の makefw では失敗することを確認)。
    - 2026-12-03: makefw 2b646b9 の修正を Windows で確かめました。samplecatalog と struct_meta だけを clean した状態から、string-catalog-sample の make (生成される 2 本もコンパイル) と struct-meta の make が成功し、certificateTest の make test が 33 件成功しました。testfw の test_long_add_srcs_keeps_recipes_short も成功しました。新しいテストは、記録用のスクリプトのパスを引用せずに sh へ渡していたため、Windows でバックスラッシュが消えて失敗しました。/ 区切りにして引用するように直しました (makefw ff2ff7d)。
    - 2026-12-04: CI 47112585492 では Windows のビルドが成功しましたが、testfw の bin_test で 2 件が失敗し、certificateTest は実行されませんでした。make -n で $(file) が未作成の OBJDIR へ書こうとして止まる不具合を直し (makefw fdc9786)、ADD_SRCS の一覧を表示するテスト自体のレシピが sh で切り詰められる問題を直しました (testfw 9cc0c7d)。
    - 2026-12-04: makefw fdc9786 と testfw 9cc0c7d の修正を Windows で確かめました。testfw の bin_test の一括の実行が 133 件成功 (省略 3 件) し、porter の make と certificateTest の make test (33 件成功) が成功しました。内容のある .warn はありません。
    - 2026-12-04: CI 47164785105 では Windows だけが失敗し、certificateTest は実行されませんでした。makefw のパスの正規化が使う $(abspath) が、PATH_MAX (mingw の make では 260) 以上の長さのパスを黙って捨て、testfw のテストの ADD_SRCS が空になりました。47112585492 の同じテストの失敗も同じ原因です。$(abspath) を使わず字句的に畳むように直し (makefw fadf311)、テストの診断を改善しました (testfw f1550a4)。
    - 2026-12-04: makefw fadf311 と testfw f1550a4 の修正を Windows で確かめました。CI とほぼ同じ長さの TEMP で、修正前は CI と同じく失敗し、修正後は合格しました。certificateTest の make test は 33 件成功しました。TEMP をさらに長くすると別の制約 (MAX_PATH) で失敗することが分かり、ルートの案件 `261130-consumable-backlog-items-phase2` の残課題 BL-009 に記録しました。
    - 2026-12-04: makefw fadf311 と testfw f1550a4 を含む CI 47219446999 (ルート 7f2932c0) が、Windows を含むすべてのジョブで成功しました。Windows でも certificateTest の 33 件が成功し、警告のまとめは 0 件です。

### 影響範囲とリスク

- **影響対象**: `framework/makefw` を使用する局所テスト (`make test`)。CI はきれいな状態からビルドするため、影響しない見込みです。
- **放置した場合のリスク**: 局所テストで、追加したテストを流さずに成功と判断するおそれがあります。

### 推奨される対応策

- **恒久対応案**: `framework/makefw` の `test.stamp` と `assured.stamp` の判定 (`makefiles` の `test` の規則と `bin_internal` のスクリプト) を調べ、実行ファイルの内容やリンクの入力を判定に含めるかを検討します。対策先は `framework/makefw` です。
- **参考情報**: 継続案件の全体管理文書 `261123-porter-remaining-backlog-phase2-overview.md` の「反映と検証の記録」(作業 WBS 4.5 から 4.10 の訂正注記)。

## BL-015 Windows の p1 の 1,000 byte の blocking で、target が base より 1.8% 低く出た

区分: 作業中摘出  
優先度 / 影響度: 低

### 概要と問題点

- **現状の事象**: Windows の `porter-bench` の `p1` (1,000 byte、`blocking`) の 3 回の測定で、`base` の中央値 30,051 [msg/s] (幅 29,974 から 30,303) に対して `target` が 29,500 [msg/s] (幅 29,436 から 29,672) となり、幅が重ならず 1.8 [%] 低く出ました。
    - 同じ条件を `base` と `target` の交互で追加 5 回測定したところ、`base` の中央値は 29,808 [msg/s] (幅 29,467 から 30,077)、`target` の中央値は 29,824 [msg/s] (幅 29,380 から 29,927) で幅が重なり、中央値の差は +0.05 [%] でした。
    - 差の大きさ (-1.8 [%]) は、ほかの条件の 3 回の幅と同じ程度です。
    - Windows の一括の送信は `sendto` の繰り返しであり、`blocking` では 1 呼び出しに 1 個しか送らないため、大きな差が出る仕組みがなく、測定のばらつきの可能性が高いと見ています。
- **本来あるべき姿**: 十分な回数の測定で、`base` と `target` の間に有意な性能低下がないことが確認されていること。

### 経緯と見送り理由

- **摘出契機**: 継続案件 `261123-porter-remaining-backlog-phase2` の Windows の性能の測定 (作業 WBS 4.12、2026-11-27、依頼 18) で判明しました。
- **今回の見送り理由**: 追加の 5 回の交互の測定で差がなく、実装上も大きな差が出る仕組みがないことから、主エージェントの判断で受入条件 4 を「条件付きで適合」としました。追加の検証はこの案件の範囲外とし、残課題一覧へ起票します。
- **継続作業での経緯と対処**: なし。

### 影響範囲とリスク

- **影響対象**: Windows の `unicast` (`blocking`、1,000 byte) の送信性能の評価。
- **放置した場合のリスク**: ばらつきではなく微小な劣化が存在する場合に、見落とす可能性があります。

### 推奨される対応策

- **恒久対応案**: 測定の回数を増やして (例えば 10 回の交互)、`base` と `target` の間に差があるかどうかを確かめます。
- **参考情報**: 継続案件の全体管理文書 `261123-porter-remaining-backlog-phase2-overview.md` の「反映と検証の記録」(作業 WBS 4.12: Windows の性能の測定)。Windows の CSV の置き場所は `C:\Users\tetsuo\AppData\Local\Temp\pb\results` と `pb\extra`。

## BL-016 porter-bench の p7 が、p6 や別の p7 の直後に起動すると "[P7] stage=connect_or_register failed" で失敗することがある

区分: 作業中摘出  
優先度 / 影響度: 低

### 概要と問題点

- **現状の事象**: `porter-bench` の `p7` が、`p6` や別の `p7` の直後に起動すると、`[P7] stage=connect_or_register failed` (終了コード 1、CSV 0 byte) で失敗することがあります。
    - Windows で 3 回 (`base` の round 1 と round 3、測り直しの中の `target` の round 3)、Linux で 1 回 (`base` の round 3) 起きており、変更の前と後の両方の版で起きています。
    - Windows で単独の起動を `base` と `target` 各 5 回行った場合は、10 回とも成功しました。
    - 変更の前と後の両方の版で起きるため、この案件の変更によるものではないと見ています。原因は未調査です。
- **本来あるべき姿**: 複数の条件を連続して実行しても、`p7` が安定して接続・登録を完了できること。

### 経緯と見送り理由

- **摘出契機**: 継続案件 `261123-porter-remaining-backlog-phase2` の Linux および Windows の性能の測定 (作業 WBS 4.12、2026-11-26 から 2026-11-27) で判明しました。
- **今回の見送り理由**: 変更の前と後の両方の版で起きる既存の事象であり、`porter-bench` の改修はこの案件 (BL-010 対策) の範囲外のため、残課題一覧へ起票します。
- **継続作業での経緯と対処**: なし。

### 影響範囲とリスク

- **影響対象**: `app/porter/prod/src/cmd/porter-bench/` による連続した性能測定の再現性と作業効率。
- **放置した場合のリスク**: 連続測定の途中で `p7` が失敗し、測り直しが必要になります。

### 推奨される対応策

- **恒久対応案**: 前の条件 (`p6` や別の `p7`) の終了後に残るソケットやポートの解放の待ちとの関係を調べ、必要に応じて待機やポートの扱いを見直します。
- **参考情報**: 継続案件の全体管理文書 `261123-porter-remaining-backlog-phase2-overview.md` の「反映と検証の記録」(作業 WBS 4.12 の Linux および Windows の性能の測定)。`app/porter/prod/src/cmd/porter-bench/`。
