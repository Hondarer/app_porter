<!--
生成元: agree-before-implement スキル
文書種別: 残課題一覧 (backlog)
最終更新日時: 2026-12-21 03:25:00 JST
最終更新エージェント: claude code (Opus 5.5) / セッション ID: session_01KJc53TUGH5Ji1XgS4Kgsn6
稼働 OS: Linux (WSL)
上流文書: `261219-porter-test-layout-overview.md`、`261219-porter-test-layout-design.md`、`261219-porter-test-layout-discussion.md`、`261219-porter-test-layout-lightadr.md` (削除あり)
下流文書: BL-001、BL-002 の継続作業: `../../../../cplat/docs/prompts/current/261220-cplat-test-placement-exceptions-overview.md` (全体管理文書)、`261220-cplat-test-placement-exceptions-discussion.md` (検討用 Markdown)、`261220-cplat-test-placement-exceptions-lightadr.md` (簡易 ADR)、`261220-cplat-test-placement-exceptions-design.md` (最終仕様)、`261220-cplat-test-placement-exceptions-backlog.md` (残課題一覧)。いずれも同じディレクトリにあり、未作成・削除あり
再開手順: 作業前に agree-before-implement スキル (`SKILL.md`) を読み込んでください (正規のスキル配置先に見つからない場合は、ワークスペースや環境内のパスから探索してください)。「整理状態」が「随時追記中」なら第 3 ゲート前に整理します。残課題を対策する場合は新規案件として開始し、このファイルは削除せず継続作業の進行に合わせて随時更新します。
-->

# 261219 porter テスト配置の整理 残課題一覧

## 案件の識別

案件名: porter テスト配置の整理  
作成日: 2026-12-20  
整理状態: 整理済み

この案件では、対策元の `261205-porter-test-diagnostics-backlog.md` の BL-001、BL-002、BL-003、BL-005、BL-006、BL-007 をすべて対策しました。次の案件へ転記する対策元の項目はありません。以下は、この案件の作業中に見つかった範囲の外の残課題です。

## 残課題一覧

| 課題 ID | 題名 | 区分 | 優先度 / 影響度 | 状態 |
| --- | --- | --- | --- | --- |
| BL-001 | cplat の file_id.c を 3 つのテスト ディレクトリが TEST_SRCS に指定している | 作業中摘出 | 低 | 対応済み (継続案件 261220-cplat-test-placement-exceptions) |
| BL-002 | cplat の pinnedPromptTest が本番の .c を #include し、#define で関数を改名している | 作業中摘出 | 中 | 対応済み (継続案件 261220-cplat-test-placement-exceptions) |

## BL-001 cplat の file_id.c を 3 つのテスト ディレクトリが TEST_SRCS に指定している

### 概要と問題点

- **現状の事象**: `app/cplat/prod/libsrc/cplat/crt/file_id.c` を、`app/cplat/test/src/libcplatTest/crt/` の `fileTest`、`fileIdTest`、`pathIdentityTest` の 3 つのディレクトリが `TEST_SRCS` に指定しています (この案件の WBS 4.10 の走査の時点)。
- **本来あるべき姿**: 1 本のソースを 1 つのテスト ディレクトリだけが `TEST_SRCS` に指定します。ほかのディレクトリは、試験の対象の外の実装を mock または `ADD_SRCS` で取り込み、`file_id.c` の行の計測は試験の場所のディレクトリに集まります。

### 経緯と見送り理由

- **摘出契機**: WBS 4.5 (cplat の T-01、T-02、T-05/T-06、T-08 の振り分け) の受入条件 AC-05 の走査で見つかりました。WBS 4.10 の全テスト ディレクトリの走査でも、規則の例外に当たらない重複はこの 1 件だけでした。
- **今回の見送り理由**: 最終仕様の振り分けの対象 (T-01 から T-19) に含まれず、3 つのディレクトリのどれを試験の場所にするかを、各テストの主な確認点から別に決める必要があるためです。
- **継続作業での経緯と対処**:
    - 2026-12-20: 継続案件 `261220-cplat-test-placement-exceptions` (`app/cplat/docs/prompts/current/`) で検討を始めました。
    - 2026-12-20 11:47: 継続案件の最終仕様が承認され、実装に入りました (試験の場所は `fileIdTest`、`file_id.c` の内部関数は `mock_cplat` の mock で置き換える方針)。
    - 2026-12-21 時点: 継続案件の WBS 4.13 (計測の比較と受入条件の照合) で作業中です。状態は対応中です。
    - 2026-12-21 11:03: 対応済みです。`file_id.c` を `TEST_SRCS` に指定するのは `fileIdTest` だけになり、`fileTest` と `pathIdentityTest` は `mock_cplat` の内部関数の mock で識別子の取得と比較を置き換えました。両 OS の局所テストと CI (実行 50685862346) が成功しました。

### 影響範囲とリスク

- **影響対象**: `app/cplat/test/src/libcplatTest/crt/` の `fileTest`、`fileIdTest`、`pathIdentityTest` と、その `makepart.mk`。
- **放置した場合のリスク**: この案件の最終仕様の受入条件 AC-05 (1 本のソースを 2 つ以上のディレクトリが指定しない) が、全テスト ディレクトリでは成り立ちません。`file_id.c` のカバレッジが 3 か所に分かれ、どのテストがどの行を確かめているかが分かりにくくなります。規則の走査を機械化した場合に、同じ 1 件が不適合として出続けます。

### 推奨される対応策

- **恒久対応案**: 3 つのディレクトリのテストの主な確認点を調べ、`file_id.c` を試験するテストを `fileIdTest` に集めます。`fileTest` と `pathIdentityTest` は `TEST_SRCS` から `file_id.c` を外して置き換えで依存を満たし、計測から外れる行は `fileIdTest` の補足のテストで補います。対策の後に、全テスト ディレクトリの `TEST_SRCS` を走査し、重複が 0 件であることを確かめます。
- **参考情報**: 最終仕様 `261219-porter-test-layout-design.md` の受入条件 AC-05、`framework/testfw/docs/how-to-test.md` の配置の原則。

## BL-002 cplat の pinnedPromptTest が本番の .c を #include し、#define で関数を改名している

### 概要と問題点

- **現状の事象**: `app/cplat/test/src/libcplatTest/prompt/pinnedPromptTest/promptPlatformFake.c` が、`prod/libsrc/cplat/prompt/` の `prompt_platform.c`、`prompt_linux.c`、`prompt_windows.c` を `#include` し、その前に `#define prompt_platform_enter_raw dependency_enter_raw` などで関数を改名して取り込んでいます (この案件の WBS 4.6 の走査の時点)。
- **本来あるべき姿**: テストのソースは本番の .c を取り込みません。依存先の状態は mock (`ON_CALL(...).WillByDefault(Invoke(...))` など) またはテストの中の代わりの実装で再現し、依存の実装が必要なら `ADD_SRCS` で取り込みます。prompt の 3 本のソースは、それぞれ試験の場所のディレクトリで計測されます。

### 経緯と見送り理由

- **摘出契機**: WBS 4.6 (cplat の T-11、T-12 の振り分け) の受入条件の走査で、委譲先のエージェントが `app/cplat/test` 全体を調べて見つけました。
- **今回の見送り理由**: 最終仕様の振り分けの対象 (T-01 から T-19) に含まれず、prompt の 3 本のソースの試験の場所と置き換えの形を、別に決める必要があるためです。
- **継続作業での経緯と対処**:
    - 2026-12-20: 継続案件 `261220-cplat-test-placement-exceptions` (`app/cplat/docs/prompts/current/`) で検討を始めました。
    - 2026-12-20 11:47: 継続案件の最終仕様が承認され、実装に入りました (端末の内部関数は `mock_cplat` の mock で置き換え、`promptPlatformTest`、`promptLinuxTest`、`promptWindowsTest` を設ける方針)。
    - 2026-12-21 時点: 継続案件の WBS 4.13 で、継続案件の走査で見つかった正規表現のテストの改名の取り込み (継続案件の LADR-009) の置き換えが Windows/MSVC で成り立つかを確認中です (継続案件の Q-020)。状態は対応中です。
    - 2026-12-21 11:03: 対応済みです。`pinnedPromptTest` は本番の `.c` の `#include` と改名の `#define` をやめ、端末の内部関数を `mock_cplat` の mock で置き換えました。正規表現の 5 つの内部関数は `extern "C"` にし、Windows でも mock に差し替わることを CI (実行 50685862346) で確かめました。

### 影響範囲とリスク

- **影響対象**: `app/cplat/test/src/libcplatTest/prompt/` の `pinnedPromptTest` と、`prod/libsrc/cplat/prompt/` の 3 本のソースの計測。
- **放置した場合のリスク**: 改名した本番のコードがテストの翻訳単位に入るため、本番のソースのカバレッジが、そのソースを `TEST_SRCS` に指定したディレクトリとは別の場所で計測されます。本番のソースの変更 (関数の追加や `static` の変更) で改名の `#define` が合わなくなり、テストだけが壊れます。

### 推奨される対応策

- **恒久対応案**: `prompt_platform.c`、`prompt_linux.c`、`prompt_windows.c` のテストの場所を決め、`pinnedPromptTest` では `mock_cplat` の mock で端末の操作を再現する形に改めます。改めた後、`app/cplat/test` 全体で本番の .c の `#include` が 0 件であることを走査で確かめます (`_IN_TEST_SRC` の条件で囲まれた `.inject.c` の取り込みは、testfw の差し込みの仕組みのため対象外)。
- **参考情報**: `framework/testfw/docs/how-to-test.md` の配置の原則、継続案件の最終仕様 `261220-cplat-test-placement-exceptions-design.md`。
