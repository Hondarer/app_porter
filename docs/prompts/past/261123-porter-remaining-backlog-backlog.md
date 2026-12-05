<!--
生成元: agree-before-implement スキル
文書種別: 残課題一覧 (backlog)
最終更新日時: 2026-11-27 12:23:27 JST
最終更新エージェント: agy (gemini-4-neon-medium、主セッション session_01KJc53RTnwmpzd7VMLf1qR9)
稼働 OS: Linux (WSL)
上流文書: `261123-porter-remaining-backlog-overview.md` (全体管理文書)、`261123-porter-remaining-backlog-design.md` (最終仕様)、`261123-porter-remaining-backlog-discussion.md` (検討用 Markdown)、`261123-porter-remaining-backlog-lightadr.md` (簡易 ADR)。転記元の残課題一覧は、`../past/261115-porter-tcp-bidir-n1-backlog.md`、`../past/261115-porter-multicast-src-contract-backlog.md`、`../past/261117-porter-transport-performance-redo-backlog.md`、`../past/261121-porter-flow-control-refine-backlog.md` です。いずれも削除されている場合があります。
下流文書: この残課題一覧を対策する継続作業は、`261123-porter-remaining-backlog-phase2-overview.md` (全体管理文書)、`261123-porter-remaining-backlog-phase2-discussion.md` (検討用 Markdown)、`261123-porter-remaining-backlog-phase2-lightadr.md` (簡易 ADR)、`261123-porter-remaining-backlog-phase2-design.md` (最終仕様)、`261123-porter-remaining-backlog-phase2-backlog.md` (残課題一覧) です。未作成の場合や、削除されている場合があります。
再開手順: このファイルを開いたエージェントは、作業の前に agree-before-implement スキルを読み込んでください。「整理状態」が「随時追記中」であれば、案件の作業中です。気付いた事項を追記し、第 3 ゲートの前に文書を再構築して整理します。「整理済み」であれば、案件は終了しており、再構築は完了しています。上流文書が存在する場合は、各課題の背景と見送りの判断を上流文書で確認します。存在しない場合は、この文書を単体の残課題一覧として扱います。このファイルの残課題を参照して新たな成果物の作成または更新を始めるときは、元案件の再開とは別の作業として扱います。その開始には agree-before-implement を原則として使い、新しい全体管理文書と検討用 Markdown から開始してください。継続作業によってこのファイルの残課題を対策する場合は、このファイルや各項目の記載を削除することなく、継続作業の開始時から検討・設計・実装・整理の各段階において、このファイルのメタ情報、各項目の状態、および経緯と対処を随時更新することを原則とします。また、フェーズ分けした対策で対処できていない項目がある場合は、当該継続作業の backlog にも必ず転記し、最新作業の backlog を見れば残件が把握できるようにしてください。最終更新エージェントのセッション情報や稼働 OS・最終更新日時が参照可能であれば再開時のコンテキストや環境差分の把握に利用し、別エージェントや別環境・別 OS からの引き継ぎ、担当変更によりセッションが見つからない場合も異常とせず、文書の記載から継続してください。
-->

# 261123 porter 残課題の対策 残課題一覧

ファイル名: `261123-porter-remaining-backlog-backlog.md`

## 案件の識別

案件名: `porter の残課題の対策`  
作成日: `2026-11-23`  
整理状態: 整理済み

この文書は、見送る決定がなされた問題点や、作業中に潜在的な問題や別問題として判明したものの、今回は対策しなかった最終的な残渣 (残課題) を記録したものです。作業期間中は気付いた時点で随時追記し、設計および実装・検証作業がすべて完了した後に、再構築して整理しています。当該作業中に解消した問題や、仕様・制約として容認した問題点は整理時に除外しています。後続の継続作業でこの文書の残課題を対策する場合は、このファイルや記載を削除せず、継続作業の開始時から進行に応じて各項目の状態および経緯と対処を随時更新します。また、フェーズ分けした対策で未対処の項目がある場合は、最新作業の backlog にも転記します。各項目はチケット管理システム (GitHub Issues、Jira など) への起票にそのまま利用できる詳細度・具体性で記載されています。

## 残課題一覧

Table: 残課題一覧

| 課題 ID | 題名 | 区分 | 優先度 / 影響度 | 状態 |
| --- | --- | --- | --- | --- |
| BL-001 | TCP 双方向 N:1 通信の実施要否判断と設計・実装 | 過去 backlog からの転記 (`../past/261115-porter-tcp-bidir-n1-backlog.md` の BL-001) | 低 | 完了 (実施しない。261123-porter-remaining-backlog-phase2-backlog.md の BL-001 で 2026-12-01 にユーザーが判断)。それまでの状態: 次フェーズへ転記 |
| BL-002 | Windows/WSL 相互接続試験のスクリプトの、Windows での実行の確認 | 過去 backlog からの転記 (`../past/261115-porter-multicast-src-contract-backlog.md` の BL-005) | 低 | 移管済 (261123-porter-remaining-backlog-phase2-backlog.md の BL-002 を経て ../current/261203-past-backlog-inventory-backlog.md の BL-001)。それまでの状態: 次フェーズへ転記 |
| BL-003 | 小さいメッセージと圧縮送信で処理件数が低下し通知遅延が増える | 過去 backlog からの転記 (`../past/261117-porter-transport-performance-redo-backlog.md` の BL-001) | 中 | 移管済 (261123-porter-remaining-backlog-phase2-backlog.md の BL-003 を経て ../current/261203-past-backlog-inventory-backlog.md の BL-002)。それまでの状態: 次フェーズへ転記 |
| BL-004 | Linux の 5,000 byte・待ち合わせ・1 スレッドの TCP 送信で処理件数が対策前より約 17% 低い | 過去 backlog からの転記 (`../past/261117-porter-transport-performance-redo-backlog.md` の BL-002) | 低 | 移管済 (261123-porter-remaining-backlog-phase2-backlog.md の BL-004 を経て ../current/261203-past-backlog-inventory-backlog.md の BL-003)。それまでの状態: 次フェーズへ転記 |
| BL-005 | Windows の圧縮送信の処理件数が測定ごとに大きく変わる | 過去 backlog からの転記 (`../past/261117-porter-transport-performance-redo-backlog.md` の BL-003) | 低 | 移管済 (261123-porter-remaining-backlog-phase2-backlog.md の BL-005 を経て ../current/261203-past-backlog-inventory-backlog.md の BL-004)。それまでの状態: 次フェーズへ転記 |
| BL-006 | multicast の多数の受信者での確認を、複数のホストで行っていない | 過去 backlog からの転記 (`../past/261121-porter-flow-control-refine-backlog.md` の BL-002) | 低 | 移管済 (261123-porter-remaining-backlog-phase2-backlog.md の BL-006 を経て ../current/261203-past-backlog-inventory-backlog.md の BL-005)。それまでの状態: 次フェーズへ転記 |
| BL-007 | Windows のビルドで、1 つのディレクトリのソースが多いと、コンパイルのコマンド行が長さの上限を超える | 過去 backlog からの転記 (`../past/261121-porter-flow-control-refine-backlog.md` の BL-003) | 中 | 対策済み (261123-porter-remaining-backlog-phase2-backlog.md の BL-007 を経て ../current/261203-past-backlog-inventory-backlog.md の BL-006。継続案件 261205-makefw-windows-long-path)。それまでの状態: 次フェーズへ転記 |
| BL-008 | Windows で、N 対 1 の送出上限を有効にすると、処理件数が約 10% 下がる | 過去 backlog からの転記 (`../past/261121-porter-flow-control-refine-backlog.md` の BL-005) | 低 | 移管済 (261123-porter-remaining-backlog-phase2-backlog.md の BL-008 を経て ../current/261203-past-backlog-inventory-backlog.md の BL-007)。それまでの状態: 次フェーズへ転記 |
| BL-009 | 開発環境に、アドレス サニタイザーとスレッド サニタイザーの実行時ライブラリ (libasan、libtsan) が導入されていない | 作業中の気付き | 低 | 完了 |
| BL-010 | unicast の待ち合わせを指定した 5,000 byte の送信が、tcp の約 0.48 倍にとどまる (複数のパケットを 1 回の呼び出しで送る方法が未実装) | 検討時見送り | 中 | 対策済み |

## BL-001 TCP 双方向 N:1 通信の実施要否判断と設計・実装

区分: 過去 backlog からの転記 (`../past/261115-porter-tcp-bidir-n1-backlog.md` の BL-001)  
優先度 / 影響度: 低

### 概要と問題点

- **現状の事象**: 採否が未決で、実装はありません。
    公開ヘッダー `app/porter/prod/include/porter/porter_type.h` に将来予定としてコメント アウトされていた `POTR_TYPE_TCP_BIDIR_N1 = 11` は削除済みですが、`app/porter/docs/architecture.md` の `potr_type` 抜粋には将来予定のコメントが残っており、過去の設計記録 `app/porter/docs/prompts/past/tcp-n1-design.md` も保管されています。  
    この通信種別を実施するかどうかの採否判断と、実施する場合の現行アーキテクチャー (`app/cplat` のネットワーク抽象化層や証明書・事前共有鍵認証を含む) に合わせた設計・実装が未着手のまま残っています。
- **本来あるべき姿**: 利用目的と要求元が明確になった段階で実施要否を判断します。
    実施する場合は、複数 SENDER から 1 台の RECEIVER への同時接続管理、RECEIVER から特定 SENDER への送信先 (`peer_id`) の識別、切断時の資源解放と再接続の扱い、公開 API と `potr_type` 列挙値の互換性、および機能仕様 (`app/porter/docs/functional-spec/`) を定義したうえで実装・検証します。  
    実施しない場合は、不要との判断を記録して本課題を完了とし、`app/porter/docs/architecture.md` に残る将来予定コメントもあわせて整理します。

### 経緯と見送り理由

- **摘出契機**: `../past/261115-porter-tcp-bidir-n1-backlog.md` の BL-001 からの転記です。
    `source-comment-cleanup-20261108` において `app/porter/prod/include/porter/porter_type.h` のコメント アウトされた列挙子 `POTR_TYPE_TCP_BIDIR_N1 = 11` を削除した際、将来予定の採否判断を失わないよう BL-025 として残課題へ移管しました。  
    その後、`source-comment-remaining-20261109` で実施要否の判断と対処をともに先送りする合意となり、`261113-source-comment-bl029-backlog.md` の BL-004 へ転記されました。
- **今回の見送り理由**: ユーザーが、利用目的と要求が定まるまで保留を続けると決めました (簡易 ADR の LADR-005)。
- **継続作業での経緯と対処**: 2026-11-23 に、継続案件 `261123-porter-remaining-backlog-phase2` を開始し、この項目を今回の範囲に含めるかどうかを検討しています (継続案件の検討用 Markdown の Q-001)。  
    2026-11-25 に、ユーザーが継続案件の対策の範囲を BL-010 だけにすると決めたため (継続案件の検討用 Markdown の Q-001、簡易 ADR の LADR-001)、状態を「次フェーズへ転記」にしました。転記先は `261123-porter-remaining-backlog-phase2-backlog.md` の BL-001 です。

### 影響範囲とリスク

- **影響対象**: `app/porter/prod/include/porter/porter_type.h` の公開通信種別 (`potr_type`)、TCP の接続・送受信・ヘルス チェック処理、`app/porter/docs/functional-spec/`、`app/porter/docs/api.md`、`app/porter/docs/architecture.md`。
- **放置した場合のリスク**: 機能が存在しないこと自体による既存機能への不具合はありません。
    ただし、利用目的や設計が固まらないまま列挙子だけを復活させると、利用者が実装済みと誤認するおそれがあります。

### 推奨される対応策

- **恒久対応案**: 利用目的、要求元、接続関係、送信先の識別方法、切断時の扱い、公開 API と列挙値の互換性、認証方式 (PSK / 証明書) との組み合わせ、および Linux と Windows 双方での検証方法を `agree-before-implement` スキルによる検討用 Markdown で合意してから設計・実装します。
    なお、過去の設計記録 `../past/tcp-n1-design.md` は通信のプラットフォーム抽象化層が `app/cplat` の `net` カテゴリへ移行する前の履歴文書であるため、そのまま適用せず現行の `cplat` API と `porter` 内部構造に合わせて再設計します。
- **参考情報**: `../../../../general/docs/prompts/past/261113-source-comment-bl029-backlog.md` の BL-004、`../../../../general/docs/prompts/past/261109-source-comment-remaining-backlog.md` の BL-025、`../past/tcp-n1-design.md`、`../../architecture.md`。

## BL-002 Windows/WSL 相互接続試験のスクリプトの、Windows での実行の確認

区分: 過去 backlog からの転記 (`../past/261115-porter-multicast-src-contract-backlog.md` の BL-005)  
優先度 / 影響度: 低

### 概要と問題点

- **現状の事象**: `bin/interop_matrix.py`、`bin_test/test_interop_matrix.py`、`docs/interop-test.md` は収録済みです。
    収録したスクリプトを Windows で実行した記録は、確認できていません。  
    転記元では、Windows/WSL 相互接続 12 組み合わせの試験スクリプト `interop_matrix.py`、生成した設定 24 個、組み合わせごとのログを、一時領域 `C:\Users\tetsuo\AppData\Local\Temp\porter-interop-20261118` に置いていました。  
    旧スクリプトには、Windows `172.28.208.1`、WSL `172.28.209.184`、ディストリビューション名 `OracleLinux8-Dev`、リポジトリの絶対パスが直接書かれていました。  
    現在の残件は、収録済みのスクリプトの Windows での実行の確認です。
- **本来あるべき姿**: 同じ試験を、別の時点や別の環境で、同じ手順でやり直せることです。

### 経緯と見送り理由

- **摘出契機**: `../past/261115-porter-multicast-src-contract-backlog.md` の BL-005 からの転記です。
    転記元の案件の受入試験で摘出しました。  
    スクリプトは、前回 (2026-11-15) の試験で使われた一時領域のスクリプトを直して使いました。
- **今回の見送り理由**: Windows のセッションが必要なためです (簡易 ADR の LADR-002)。
- **継続作業での経緯と対処**: 2026-11-23 に、継続案件 `261123-porter-remaining-backlog-phase2` を開始し、この項目を今回の範囲に含めるかどうかを検討しています (継続案件の検討用 Markdown の Q-001)。  
    2026-11-25 に、ユーザーが継続案件の対策の範囲を BL-010 だけにすると決めたため (継続案件の検討用 Markdown の Q-001、簡易 ADR の LADR-001)、状態を「次フェーズへ転記」にしました。転記先は `261123-porter-remaining-backlog-phase2-backlog.md` の BL-002 です。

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

区分: 過去 backlog からの転記 (`../past/261117-porter-transport-performance-redo-backlog.md` の BL-001)  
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

- **摘出契機**: `../past/261117-porter-transport-performance-redo-backlog.md` の BL-001 からの転記です。
    `../past/261115-porter-reject-recovery-backlog.md` の BL-002 からの引き継ぎです。
- **今回の見送り理由**: この案件の `unicast` の計測 (最終仕様の作業 4) と領域が重なりますが、原因が複数に分かれる見込みのため、範囲に含めませんでした (簡易 ADR の LADR-002)。
    この案件の計測で分かったことは、「参考情報」に記載しました。
- **継続作業での経緯と対処**: 2026-11-23 に、継続案件 `261123-porter-remaining-backlog-phase2` を開始し、この項目を今回の範囲に含めるかどうかを検討しています (継続案件の検討用 Markdown の Q-001)。  
    2026-11-25 に、ユーザーが継続案件の対策の範囲を BL-010 だけにすると決めたため (継続案件の検討用 Markdown の Q-001、簡易 ADR の LADR-001)、状態を「次フェーズへ転記」にしました。転記先は `261123-porter-remaining-backlog-phase2-backlog.md` の BL-003 です。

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

区分: 過去 backlog からの転記 (`../past/261117-porter-transport-performance-redo-backlog.md` の BL-002)  
優先度 / 影響度: 低

### 概要と問題点

- **現状の事象**: ユーザーが既知の特性として残すと決めた項目です。
    Linux (WSL) のループバックで、5,000 byte のメッセージをブロッキング送信・1 スレッドで送る条件の処理件数が、`TCP_NODELAY` を有効にする前の 14,455 件/秒 から 11,953 件/秒 へ 17.3% 下がりました (5 回の中央値。5 回の最小どうしでは 20.3%)。  
    同じ条件の通知遅延は短くなっています (p50 が 556.7 µs から 96.2 µs)。
- **本来あるべき姿**: 未確定です。
    対策前は、OS が複数のメッセージをまとめて送り出すことで処理件数が高かったという見方がありますが、推測で未検証です。

### 経緯と見送り理由

- **摘出契機**: `../past/261117-porter-transport-performance-redo-backlog.md` の BL-002 からの転記です。
    転記元の案件の性能の測定 (2026-11-17) で確認しました。
- **今回の見送り理由**: この案件の範囲に含めませんでした (簡易 ADR の LADR-002)。
- **継続作業での経緯と対処**: 2026-11-23 に、継続案件 `261123-porter-remaining-backlog-phase2` を開始し、この項目を今回の範囲に含めるかどうかを検討しています (継続案件の検討用 Markdown の Q-001)。  
    2026-11-25 に、ユーザーが継続案件の対策の範囲を BL-010 だけにすると決めたため (継続案件の検討用 Markdown の Q-001、簡易 ADR の LADR-001)、状態を「次フェーズへ転記」にしました。転記先は `261123-porter-remaining-backlog-phase2-backlog.md` の BL-004 です。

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

区分: 過去 backlog からの転記 (`../past/261117-porter-transport-performance-redo-backlog.md` の BL-003)  
優先度 / 影響度: 低

### 概要と問題点

- **現状の事象**: Windows の TCP の圧縮の条件で、同じ版でも測定ごとに処理件数の中央値が大きく変わります。
    たとえば、64 byte・圧縮・4 スレッドの対策前の版は、2 回の測定で 39,992 件/秒 と 113,603 件/秒 でした。  
    この条件では、版の差と測定の変動を区別できません。
- **本来あるべき姿**: 同じ版の測定が、版の比較に使える程度に再現することです。

### 経緯と見送り理由

- **摘出契機**: `../past/261117-porter-transport-performance-redo-backlog.md` の BL-003 からの転記です。
    転記元の案件の Windows の測定 (2026-11-17) で確認しました。
- **今回の見送り理由**: Windows のセッションが必要なためです (簡易 ADR の LADR-002)。
- **継続作業での経緯と対処**: 2026-11-23 に、継続案件 `261123-porter-remaining-backlog-phase2` を開始し、この項目を今回の範囲に含めるかどうかを検討しています (継続案件の検討用 Markdown の Q-001)。  
    2026-11-25 に、ユーザーが継続案件の対策の範囲を BL-010 だけにすると決めたため (継続案件の検討用 Markdown の Q-001、簡易 ADR の LADR-001)、状態を「次フェーズへ転記」にしました。転記先は `261123-porter-remaining-backlog-phase2-backlog.md` の BL-005 です。

### 影響範囲とリスク

- **影響対象**: Windows の圧縮送信の性能の評価。
- **放置した場合のリスク**: BL-003 の調査で、改善の効果を判定できません。

### 推奨される対応策

- **恒久対応案**: BL-003 の調査の最初に、同じ版を繰り返し測って変動の幅と要因 (実行の順序、スレッドの配置、測定時間) を確かめ、測定の方法を決めます。
- **参考情報**: `../past/261117-porter-transport-performance-redo-discussion.md` の「Windows の結果」と「未解決の事項」。
    測定プログラムと結果の保存先は、`C:\Users\tetsuo\AppData\Local\Temp\porter-transport-perf-redo-20261117` です。

## BL-006 multicast の多数の受信者での確認を、複数のホストで行っていない

区分: 過去 backlog からの転記 (`../past/261121-porter-flow-control-refine-backlog.md` の BL-002)  
優先度 / 影響度: 低

### 概要と問題点

- **現状の事象**: 同じホストの 16 個と 32 個の受信者では確認済みです。
    複数のホストでは確認していません。  
    同じホストでは、CPU の取り合いで、受信者の遅れ方が実機と変わります。
- **本来あるべき姿**: 複数のホストの多数の受信者で、猶予時間、除外する数の上限、予算の既定値が妥当であることを確認します。

### 経緯と見送り理由

- **摘出契機**: `../past/261121-porter-flow-control-refine-backlog.md` の BL-002 からの転記です。
    転記元の案件の前提検討時に見送りました (`../past/261121-porter-flow-control-refine-discussion.md` の Q-013。転記元が対策した残課題一覧の BL-008 からの継続)。
- **今回の見送り理由**: 複数のホストの環境が必要なためです (簡易 ADR の LADR-002)。
- **継続作業での経緯と対処**: 2026-11-23 に、継続案件 `261123-porter-remaining-backlog-phase2` を開始し、この項目を今回の範囲に含めるかどうかを検討しています (継続案件の検討用 Markdown の Q-001)。  
    2026-11-25 に、ユーザーが継続案件の対策の範囲を BL-010 だけにすると決めたため (継続案件の検討用 Markdown の Q-001、簡易 ADR の LADR-001)、状態を「次フェーズへ転記」にしました。転記先は `261123-porter-remaining-backlog-phase2-backlog.md` の BL-006 です。

### 影響範囲とリスク

- **影響対象**: `multicast` と `broadcast` の既定の構成。
- **放置した場合のリスク**: 実機の多数の受信者で、既定値が適さない可能性があります。

### 推奨される対応策

- **恒久対応案**: 複数のホスト (またはコンテナーとネットワークの遅延の模擬) で、転記元の最終仕様の受入条件 5 と 6 と同じ確認を行い、既定値を見直します。
- **参考情報**: `../past/261121-porter-flow-control-refine-design.md` の「既定値の根拠と確認」と受入条件 5、6。

## BL-007 Windows のビルドで、1 つのディレクトリのソースが多いと、コンパイルのコマンド行が長さの上限を超える

区分: 過去 backlog からの転記 (`../past/261121-porter-flow-control-refine-backlog.md` の BL-003)  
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

- **摘出契機**: `../past/261121-porter-flow-control-refine-backlog.md` の BL-003 からの転記です。
    作業中の気付き (2026-11-22。Windows のセッションでの、作業用のブランチの MSVC のビルドの確認で判明)。
- **今回の見送り理由**: `framework/makefw` の共通の仕組みの変更で、Windows (MSVC) での確認が必要なためです (簡易 ADR の LADR-002)。
- **継続作業での経緯と対処**: 2026-11-23 に、継続案件 `261123-porter-remaining-backlog-phase2` を開始し、この項目を今回の範囲に含めるかどうかを検討しています (継続案件の検討用 Markdown の Q-001)。  
    2026-11-25 に、ユーザーが継続案件の対策の範囲を BL-010 だけにすると決めたため (継続案件の検討用 Markdown の Q-001、簡易 ADR の LADR-001)、状態を「次フェーズへ転記」にしました。転記先は `261123-porter-remaining-backlog-phase2-backlog.md` の BL-007 です。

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

区分: 過去 backlog からの転記 (`../past/261121-porter-flow-control-refine-backlog.md` の BL-005)  
優先度 / 影響度: 低

### 概要と問題点

- **現状の事象**: Windows の `porter-bench` の `p2` (N 対 1 サーバー、クライアント 4、64 byte、10,000 件) で、OS の受信バッファーに基づく送出上限を有効にすると、無効の場合に比べて、処理件数が約 10% 下がります (15 回の中央値で 80,052 と 89,075 件/秒)。
    Linux の同じ条件では、差は約 3% です。  
    Windows の受信バッファーは 4 MiB (幅 834 パケット) で、順番の許可にはなっていません。  
    欠落と切断はありません。
- **本来あるべき姿**: 送出上限の有無の差が、5% 以内であること (転記元の案件の受入条件 7 の基準)。

### 経緯と見送り理由

- **摘出契機**: `../past/261121-porter-flow-control-refine-backlog.md` の BL-005 からの転記です。
    作業中の気付き (2026-11-23。受入条件 11 の Windows での測定)。
- **今回の見送り理由**: Windows のセッションが必要なためです (簡易 ADR の LADR-002)。
- **継続作業での経緯と対処**: 2026-11-23 に、継続案件 `261123-porter-remaining-backlog-phase2` を開始し、この項目を今回の範囲に含めるかどうかを検討しています (継続案件の検討用 Markdown の Q-001)。  
    2026-11-25 に、ユーザーが継続案件の対策の範囲を BL-010 だけにすると決めたため (継続案件の検討用 Markdown の Q-001、簡易 ADR の LADR-001)、状態を「次フェーズへ転記」にしました。転記先は `261123-porter-remaining-backlog-phase2-backlog.md` の BL-008 です。

### 影響範囲とリスク

- **影響対象**: Windows の `unicast_bidir_n1`。
- **放置した場合のリスク**: Windows の N 対 1 サーバーで、処理件数が 1 割ほど低くなります。

### 推奨される対応策

- **恒久対応案**: Windows で、送出上限の有効と無効の差の内訳 (フロー制御パケットの数、ロックの待ち、送出可否の確認の時間) を計測し、原因を特定します。
    Linux で効果があった対策 (送出可否の記録) が、Windows で働いているかも確かめます。
- **参考情報**: コマンドは `porter-bench --cond p2 --bytes 64 --count 10000 --warmup 1000 --clients 4 --reply-mode ext --inflight 16 --receive-buffer-limit on|off --config window_size=64`。

## BL-009 開発環境に、アドレス サニタイザーとスレッド サニタイザーの実行時ライブラリ (libasan、libtsan) が導入されていない

区分: 作業中の気付き  
優先度 / 影響度: 低

### 概要と問題点

- **現状の事象**: この開発環境 (Oracle Linux 8、GCC 8.5.0) には、パッケージ `libasan` と `libtsan` が導入されていません。`/usr/lib/gcc/x86_64-redhat-linux/8/libasan.so` はありますが、中身は `/usr/lib64/libasan.so.5.0.0` を指すリンカー スクリプトで、指す先のファイルがありません。そのため、`-fsanitize=address` を付けたコンパイルは通り、リンクで `cannot find /usr/lib64/libasan.so.5.0.0` になります。`libtsan` は、リンカー スクリプトもありません。makefw にも、サニタイザーを有効にするビルドの構成や手順は、ありません。
- **本来あるべき姿**: 未定です。サニタイザーを開発と CI の確認の手段として使うかどうかを、まず判断する必要があります。使わない選択もあり得ます (ユーザーの 2026-11-23 のコメント)。

### 経緯と見送り理由

- **摘出契機**: 作業中の気付き (2026-11-23。最終仕様の作業 5 の、SIGSEGV の再現の試験の用意で判明)。最終仕様の作成の時点では、リンカー スクリプトの存在から、`libasan` があると誤って判断していました。
- **今回の見送り理由**: この案件の作業 5 は、システムへ導入せずに、OS の公式のリポジトリのパッケージ (`libasan-8.5.0-31.0.1.el8_10.x86_64.rpm`) をセッションの一時領域へ展開し、`LIBRARY_PATH` と `LD_LIBRARY_PATH` で参照する方法で行いました。環境への導入と、サニタイザーを使うかどうかの判断は、この案件の範囲の外です。
- **継続作業での経緯と対処**: 2026-11-23 に、継続案件 `261123-porter-remaining-backlog-phase2` を開始し、この項目を今回の範囲に含めるかどうかを検討しています (継続案件の検討用 Markdown の Q-001)。  
    2026-11-25 に、ユーザーがサニタイザーを導入しないと決めたため (継続案件の検討用 Markdown の Q-007、簡易 ADR の LADR-007)、この項目を「完了」として閉じました。継続案件の残課題一覧へは転記していません。必要になった場合の一時的な使い方は、この項目の「暫定対応案」に残しています。

### 影響範囲とリスク

- **影響対象**: メモリの不正な参照とデータ競合の調査。開発環境と、CI のコンテナー (定義は別のリポジトリ)。
- **放置した場合のリスク**: サニタイザーが必要になるたびに、パッケージの展開とビルドのフラグの追加を、手作業で行うことになります。スレッド サニタイザーは、同じ方法で使えるかを確かめていません。

### 推奨される対応策

- **恒久対応案** (未決定): サニタイザーを使うと判断した場合は、開発環境と CI のコンテナーへ `libasan` と `libtsan` を導入し、makefw にサニタイザーを有効にするビルドの指定の方法を用意して、手順を文書にします。使わないと判断した場合は、その判断を記録して、この項目を閉じます。
- **暫定対応案**: `dnf download libasan` で取得したパッケージを `rpm2cpio` で一時領域へ展開し、展開先の `usr/lib64` に `libasan.so` から `libasan.so.5.0.0` へのシンボリック リンクを作って、`LIBRARY_PATH` (リンク時) と `LD_LIBRARY_PATH` (実行時) に指定します。フラグ (`-fsanitize=address -fno-omit-frame-pointer -g`) は、作業ツリーの複製の `app/<name>/makepart.mk` で `CFLAGS`、`CXXFLAGS`、`LDFLAGS` に加えます。

## BL-010 unicast の待ち合わせを指定した 5,000 byte の送信が、tcp の約 0.48 倍にとどまる (複数のパケットを 1 回の呼び出しで送る方法が未実装)

区分: 検討時見送り  
優先度 / 影響度: 中

### 概要と問題点

- **現状の事象**: `unicast` で、1 つのメッセージが複数の外側パケットに分かれる大きさ (5,000 byte は 4 パケット) を、待ち合わせを指定して送ると、処理件数が `tcp` の約 0.48 倍です (この案件の、パケットごとのヘルス チェックのスレッドの起床を外す変更の後。変更の前は 0.34)。送信スレッドは、外側パケットごとに `cplat_socket_sendto()` を呼び、この条件では、1 パケットあたりのカーネルの時間が約 32 µs あります (送信の指定なしでは約 5 µs)。
- **本来あるべき姿**: `unicast` の処理件数が、同じ条件の `tcp` に対して、数倍の劣化になっていないこと (この案件の基準では、比が 0.5 以上)。

### 経緯と見送り理由

- **摘出契機**: 検討時の見送り (2026-11-23。この案件の検討用 Markdown の Q-007、簡易 ADR の LADR-007)。対策元は、`../past/261121-porter-flow-control-refine-backlog.md` の BL-001 です。
- **今回の見送り理由**: 対策 (複数のパケットを 1 回の呼び出しで送る方法) は、`app/cplat` への関数の追加、`framework/testfw` の mock、porter の送信スレッドの UDP の送出の作り直しを伴い、送信ウィンドウとフロー制御の更新の順序などの設計が必要なためです。ユーザーが、別の案件で設計すると決めました。
- **継続作業での経緯と対処**: 2026-11-23 に、継続案件 `261123-porter-remaining-backlog-phase2` を開始し、この項目を今回の範囲に含めるかどうかを検討しています (継続案件の検討用 Markdown の Q-001)。  
    2026-11-25 に、ユーザーがこの項目を継続案件の対策の範囲にすると決めました (継続案件の検討用 Markdown の Q-001)。合意した方針は、適用の範囲を UDP の DATA の送出のすべて (1 対 1 の 4 つの通信種別と N 対 1。暗号化と複数経路を含む)、Windows も Registered I/O などで一括の送信にする、Linux の性能の基準は待ち合わせを指定した 5,000 byte の `tcp` との比が 0.5 以上でほかの条件が下がらない、一部だけ送れた場合の残りは 1 個ずつ 1 回ずつ試みる、です (簡易 ADR の LADR-003 から LADR-006)。Windows の実装の担当、Registered I/O の実現性の確認、cplat の API の形、Windows の性能の基準、N 対 1 のまとめる単位を、追加の質問 (Q-008 から Q-014) で確認しています。  
    2026-11-25 に、追加の質問の回答で、次を決めました (簡易 ADR の LADR-002、LADR-003、LADR-004、LADR-008、LADR-009)。Linux のセッションが Windows の実装の初版まで書き、Windows のセッションがビルド、テスト、測定を行う。最終仕様の前に Windows で Registered I/O の試作を行い、使えない、または速くない場合は Windows を `sendto` の繰り返しにする。cplat には、呼び出し元のバッファーを渡して先頭から送れた個数を返す同期の関数を追加する。N 対 1 は同じピア宛てに続くパケットだけをまとめる。Windows の基準は、変更の前より待ち合わせを指定した 5,000 byte の処理件数が上がり、ほかの条件が下がらないこと。現在は、Windows の試作の結果を待っています。  
    2026-11-25 に、Windows の試作で、Registered I/O のソケットでは `WSAEventSelect()`、`sendto`、`recvfrom` が `WSAENOTSOCK` で失敗すると分かり、Windows の一括の送信は `sendto` の繰り返しに確定しました。最終仕様 `261123-porter-remaining-backlog-phase2-design.md` を作成し、状態を「対応中」にしました。確定した方針は、cplat に登録したソケットの一括の送信の関数 (`cplat_socket_watch_sendto_multi()`。Linux は `sendmmsg()`) を追加し、porter の送信スレッドが UDP の DATA を、1 対 1 は送信キューに続く外側パケットを、N 対 1 は同じピア宛てに続く外側パケットを、最大 16 個まで 1 回で送る、です。Windows の処理件数が上がることの確認と、暗号化と複数経路の性能の測定は、継続案件の残課題一覧の BL-012 と BL-013 へ送りました。  
    2026-11-27 に、`framework/testfw`、`app/cplat`、`app/porter` の実装および Linux・Windows 双方での検証を完了し、サブモジュール (testfw `75cd774`、cplat `8252c026`、porter `063d8cc`) と親リポジトリ (`dbc28819`) を main へ push しました。Linux はビルド、`make test` (cplat 2,243 件、porter 985 件、訂正後の `potrFlowControlTest` 163 件を含む)、`check_functional_spec.py`、性能測定 (受入条件 1 から 3 すべて適合。`p1` 5,000 byte `blocking` の `target` ÷ `tcp` は 0.97、`base` 比 +101.5 [%]) が完了しています。Windows はビルド、テスト (cplat 2,105 件、porter 768 件と変更対象 3 テスト)、性能測定 (依頼 18。9 条件中 8 条件適合、`p1` 5,000 byte `blocking` は +20.8 [%] で `tcp` 比 0.83、`p1` 1,000 byte `blocking` は 3 回測定で -1.8 [%] だが追加 5 回交互測定で +0.05 [%] のため主エージェント判断で条件付きで適合) が完了しています。CI `45888369745` の結果待ちのため、状態は「対応中」のままとし、CI 確認後に最終状態を確定します。

### 影響範囲とリスク

- **影響対象**: `unicast` (および、同じ送出の経路を使う UDP の通信種別) で、1,400 byte (`max_payload`) を超えるメッセージを、待ち合わせを指定して送る用途。
- **放置した場合のリスク**: この用途で、porter の UDP が TCP の約半分の処理件数にとどまります。ループバックでの値で、実際のネットワークでの差は未確認です。

### 推奨される対応策

- **恒久対応案**: `app/cplat` の net カテゴリに、複数のデータグラムを 1 回で送る関数を追加し (Linux は `sendmmsg()`、Windows は 1 個ずつの繰り返し、または相当の機能)、porter の送信スレッドが、送信キューに同時にある複数の外側パケット (少なくとも、1 つのメッセージを分けたパケット) をまとめて送るようにします。設計で決める点は、一部だけ送れた場合の扱い、通番、送信ウィンドウへの登録、フロー制御の許可数との関係、再送、経路が複数の場合、適用する通信種別 (`unicast_bidir`、N 対 1、`multicast`、`broadcast`) です。受信側の一括の受信 (`recvmmsg()`) の効果は、確かめていません。
- **参考情報**: 一時領域の複製での実験 (2026-11-23。1 対 1 の `unicast`、経路 1 つ、最大 16 個を `sendmmsg()` で送る試作。起床を外す変更を含む。再現の試験と同時に測った参考の値): 待ち合わせを指定した 5,000 byte の処理件数は、5,624 と 5,365 件/秒が、9,366 と 11,787 件/秒になり、`tcp` (11,586 と 12,154 件/秒) との比は、0.44 から 0.49 が、0.81 から 0.97 になりました。送信の指定なしの 5,000 byte (比 0.58 から 0.65) と、1,000 byte では、はっきりした効果は見えませんでした。`strace` では、5,100 メッセージに対して、`sendmmsg` が 5,103 回、`sendto` が 488 回でした。試作は一時領域にあり、リポジトリには入っていません。
