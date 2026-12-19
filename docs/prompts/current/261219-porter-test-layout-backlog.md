<!--
生成元: agree-before-implement スキル
文書種別: 残課題一覧 (backlog)
最終更新日時: 2026-12-20 08:20:00 JST
最終更新エージェント: claude code / セッション ID: session_01KJc53T1R1GDcwNHSVt5a4a
稼働 OS: Linux (WSL)
上流文書: `261219-porter-test-layout-overview.md`、`261219-porter-test-layout-design.md`、`261219-porter-test-layout-discussion.md`、`261219-porter-test-layout-lightadr.md` (削除あり)
下流文書: `../../../../cplat/docs/prompts/current/261220-cplat-test-placement-exceptions-overview.md` ほか同じ案件の文書 (未作成・削除あり)
再開手順: 作業前に agree-before-implement スキル (`SKILL.md`) を読み込んでください (正規のスキル配置先に見つからない場合は、ワークスペースや環境内のパスから探索してください)。「整理状態」が「随時追記中」なら第 3 ゲート前に整理します。残課題を対策する場合は新規案件として開始し、このファイルは削除せず継続作業の進行に合わせて随時更新します。
-->

# 261219 porter テスト配置の整理 残課題一覧

## 案件の識別

案件名: porter テスト配置の整理  
作成日: 2026-12-20  
整理状態: 随時追記中

## 残課題一覧

| 課題 ID | 題名 | 区分 | 優先度 / 影響度 | 状態 |
| --- | --- | --- | --- | --- |
| BL-001 | cplat の file_id.c を 3 つのテスト ディレクトリが TEST_SRCS に指定している | 作業中摘出 | 低 | 検討中 (継続案件 261220-cplat-test-placement-exceptions) |
| BL-002 | cplat の pinnedPromptTest が本番の .c を #include し、#define で関数を改名している | 作業中摘出 | 中 | 検討中 (継続案件 261220-cplat-test-placement-exceptions) |

## BL-001 cplat の file_id.c を 3 つのテスト ディレクトリが TEST_SRCS に指定している

### 概要と問題点

- **現状の事象**: `app/cplat/prod/libsrc/cplat/crt/file_id.c` を、`app/cplat/test/src/libcplatTest/crt/` の `fileTest`、`fileIdTest`、`pathIdentityTest` の 3 つのディレクトリが `TEST_SRCS` に指定しています。
- **本来あるべき姿**: 1 本のソースを 1 つのテスト ディレクトリだけが `TEST_SRCS` に指定し、ほかのディレクトリは依存の実装として `ADD_SRCS` で取り込むか、代わりの実装を使います。

### 経緯と見送り理由

- **摘出契機**: WBS 4.5 (cplat の T-01、T-02、T-05/T-06、T-08 の振り分け) の受入条件 AC-05 の走査で見つかりました。
- **今回の見送り理由**: 最終仕様の振り分けの対象 (T-01 から T-19) に含まれず、3 つのディレクトリのどれを試験の場所にするかを、各テストの主な確認点から決める必要があるためです。
- **継続作業での経緯と対処**: 2026-12-20 に、継続案件 `261220-cplat-test-placement-exceptions` (`app/cplat/docs/prompts/current/`) で検討を始めました。状態は検討中です。

### 影響範囲とリスク

- 最終仕様の受入条件 AC-05 (全テスト ディレクトリで、1 本のソースを 2 つ以上のディレクトリが指定しない) が、この 1 件で成り立ちません。
- `file_id.c` のカバレッジが 3 か所に分かれ、どのテストがどの行を確かめているかが分かりにくくなります。

### 推奨される対応策

- 3 つのディレクトリのテストの主な確認点を調べ、`file_id.c` を試験するテストを `fileIdTest` に集めます。`fileTest` と `pathIdentityTest` では `file_id.c` を `ADD_SRCS` に移し、計測から外れる行は `fileIdTest` の補足のテストで補います。

## BL-002 cplat の pinnedPromptTest が本番の .c を #include し、#define で関数を改名している

### 概要と問題点

- **現状の事象**: `app/cplat/test/src/libcplatTest/prompt/pinnedPromptTest/promptPlatformFake.c` が、`prod/libsrc/cplat/prompt/` の `prompt_platform.c`、`prompt_linux.c`、`prompt_windows.c` を `#include` し、その前に `#define prompt_platform_enter_raw dependency_enter_raw` などで関数を改名して取り込んでいます。
- **本来あるべき姿**: テストのソースは本番の .c を取り込まず、依存先の状態はテストの中の代わりの実装 (mock の `ON_CALL(...).WillByDefault(Invoke(...))` など) で再現します。依存の実装が必要なら `ADD_SRCS` で取り込みます。

### 経緯と見送り理由

- **摘出契機**: WBS 4.6 (cplat の T-11、T-12 の振り分け) の受入条件の走査で、委譲先のエージェントが app/cplat/test 全体を調べて見つけました。
- **今回の見送り理由**: 最終仕様の振り分けの対象 (T-01 から T-19) に含まれず、prompt の 3 本のソースの試験の場所と代わりの実装の形を、別に決める必要があるためです。
- **継続作業での経緯と対処**: 2026-12-20 に、継続案件 `261220-cplat-test-placement-exceptions` (`app/cplat/docs/prompts/current/`) で検討を始めました。状態は検討中です。

### 影響範囲とリスク

- 改名した本番のコードがテストの翻訳単位に入るため、本番のソースのカバレッジが、そのソースを `TEST_SRCS` に指定したディレクトリとは別の場所で計測されます。
- 本番のソースの変更 (関数の追加や static の変更) で、改名の `#define` が合わなくなり、テストだけが壊れます。

### 推奨される対応策

- `prompt_platform.c`、`prompt_linux.c`、`prompt_windows.c` のテストの場所を決め、`pinnedPromptTest` では mock_cplat またはテストの中の代わりの実装で端末の操作を再現する形に改めます。
- 改めた後、`app/cplat/test` 全体で本番の .c の `#include` が 0 件であることを走査で確かめます (`_IN_TEST_SRC` の条件で囲まれた `.inject.c` の取り込みは、testfw の差し込みの仕組みのため対象外)。
