<!--
生成元: agree-before-implement スキル
文書種別: 簡易 ADR (lightadr)
最終更新日時: 2026-12-24 12:56:50 JST
最終更新エージェント: claude code / セッション ID: session_01KJc53T1R1GDcwNHSVt5a4a
稼働 OS: Linux (WSL)
上流文書: `261219-porter-service-reorganization-overview.md`、`261219-porter-service-reorganization-discussion.md` (削除あり)
再開手順: 作業前に agree-before-implement スキル (`SKILL.md`) を読み込んでください (正規のスキル配置先に見つからない場合は、ワークスペースや環境内のパスから探索してください)。上流の `overview.md` がある場合はそこから進行位置を確認し、なければ単体の決定事項の記録として扱います。
-->

# 261219 porter サービス再編成 簡易 ADR

この文書は、検討で得られた事実、ユーザーの選択とコメント、および現時点で有効な決定事項をまとめた簡易 ADR (Architectural Decision Record) です。

## 決定事項一覧

| 決定 ID | 題名 | 最終更新日 | 源泉 |
| --- | --- | --- | --- |
| [LADR-001](#ladr-001-前提と互換性の方針) | 前提と互換性の方針 | 2026-12-19 | [Q-001](261219-porter-service-reorganization-discussion.md#q-001-リポジトリの外の利用者の有無) |
| [LADR-002](#ladr-002-案件の範囲とフェーズ) | 案件の範囲とフェーズ | 2026-12-19 | [Q-002](261219-porter-service-reorganization-discussion.md#q-002-この案件で実装まで進める範囲)、[Q-003](261219-porter-service-reorganization-discussion.md#q-003-後続の案件の分け方)、[Q-004](261219-porter-service-reorganization-discussion.md#q-004-フェーズの区切りの採否)、[Q-005](261219-porter-service-reorganization-discussion.md#q-005-判定関数への置き換えの先行)、[Q-006](261219-porter-service-reorganization-discussion.md#q-006-udp-と-tcp-の実装順) |
| [LADR-003](#ladr-003-通信種別と役割の名前と番号) | 通信種別と役割の名前と番号 | 2026-12-19 | [Q-007](261219-porter-service-reorganization-discussion.md#q-007-未実装の通信種別の公開時期)、[Q-009](261219-porter-service-reorganization-discussion.md#q-009-役割の列挙子の名前)、[Q-010](261219-porter-service-reorganization-discussion.md#q-010-通信種別の列挙値の番号)、[Q-011](261219-porter-service-reorganization-discussion.md#q-011-旧設定名を読み込んだ場合の扱い)、[Q-083](261219-porter-service-reorganization-discussion.md#q-083-移行の間の通信種別の番号) |
| [LADR-004](#ladr-004-group-の設定の書式) | GROUP の設定の書式 | 2026-12-19 | [Q-012](261219-porter-service-reorganization-discussion.md#q-012-group-のポートの設定キー)、[Q-013](261219-porter-service-reorganization-discussion.md#q-013-メンバー定義の書式)、[Q-020](261219-porter-service-reorganization-discussion.md#q-020-マルチキャストとブロードキャストの-group-の参加者の列挙)、[Q-045](261219-porter-service-reorganization-discussion.md#q-045-名簿のアドレスの範囲の重なり)、[Q-046](261219-porter-service-reorganization-discussion.md#q-046-マルチキャストとブロードキャストの-group-の名簿の中身) |
| [LADR-005](#ladr-005-自局のメンバー-id-の渡し方) | 自局のメンバー ID の渡し方 | 2026-12-19 | [Q-040](261219-porter-service-reorganization-discussion.md#q-040-cidr-を書いたメンバーの意味)、[Q-014](261219-porter-service-reorganization-discussion.md#q-014-自局のメンバー-id-を渡す-api-の形)、[Q-015](261219-porter-service-reorganization-discussion.md#q-015-メンバー-id-と-peer_id-の関係)、[Q-044](261219-porter-service-reorganization-discussion.md#q-044-自局のメンバー-id-を自動で決める照合の規則)、[Q-019](261219-porter-service-reorganization-discussion.md#q-019-udp-ユニキャスト-group-の動的な加入)、[Q-047](261219-porter-service-reorganization-discussion.md#q-047-範囲で書いたメンバーの-id-の書き方)、[Q-053](261219-porter-service-reorganization-discussion.md#q-053-範囲で書いたメンバーの-id-とピアの区別の方法の転換)、[Q-054](261219-porter-service-reorganization-discussion.md#q-054-端局の組で区別するピアの-peer_id)、[Q-057](261219-porter-service-reorganization-discussion.md#q-057-範囲で書いたメンバーの端局の経路をまたいだ対応)、[Q-060](261219-porter-service-reorganization-discussion.md#q-060-送信先を指定するための-peer_id-の引き方)、[Q-061](261219-porter-service-reorganization-discussion.md#q-061-まだ受信していない範囲の端局のアドレスを指定した場合)、[Q-068](261219-porter-service-reorganization-discussion.md#q-068-範囲の端局が新しいセッションで送ってきた場合)、[Q-085](261219-porter-service-reorganization-discussion.md#q-085-切断した範囲の端局のピアの扱い)、[Q-086](261219-porter-service-reorganization-discussion.md#q-086-解放した-peer_id-の再利用)、[Q-092](261219-porter-service-reorganization-discussion.md#q-092-peer_id-の値の上限に達した場合の扱い)、[Q-094](261219-porter-service-reorganization-discussion.md#q-094-開始時刻の小さい新しいセッションの扱い)、[Q-095](261219-porter-service-reorganization-discussion.md#q-095-解放した範囲の端局のセッションから遅れて届いたパケット)、[Q-096](261219-porter-service-reorganization-discussion.md#q-096-範囲のアドレスが別の端局へ割り当て直された場合)、[Q-098](261219-porter-service-reorganization-discussion.md#q-098-raw-の欠番と満杯による切断での範囲の端局の扱い)、[Q-099](261219-porter-service-reorganization-discussion.md#q-099-解放したセッションの記録の対象と期限)、[Q-100](261219-porter-service-reorganization-discussion.md#q-100-固定の相手の個別切断と-fin-の後の同じセッション)、[Q-102](261219-porter-service-reorganization-discussion.md#q-102-fin-を送ってからのアドレスの持ち替え) |
| [LADR-006](#ladr-006-送信者の識別) | 送信者の識別 | 2026-12-19 | [Q-041](261219-porter-service-reorganization-discussion.md#q-041-cidr-のメンバーの実際のアドレスの知り方)、[Q-016](261219-porter-service-reorganization-discussion.md#q-016-送信者の識別方法とパケット形式)、[Q-017](261219-porter-service-reorganization-discussion.md#q-017-自局から戻ったデータの除外方法)、[Q-018](261219-porter-service-reorganization-discussion.md#q-018-同一ホストの複数参加者の対応範囲)、[Q-062](261219-porter-service-reorganization-discussion.md#q-062-範囲のメンバーに自局が含まれる場合の自局から戻ったデータの照合)、[Q-064](261219-porter-service-reorganization-discussion.md#q-064-自局から戻ったデータの照合の鍵の確定) |
| [LADR-007](#ladr-007-資源の削減効果の合否基準) | 資源の削減効果の合否基準 | 2026-12-19 | [Q-008](261219-porter-service-reorganization-discussion.md#q-008-資源の削減効果の合否基準) |
| [LADR-008](#ladr-008-送信の検査と戻り値と通知) | 送信の検査と戻り値と通知 | 2026-12-19 | [Q-021](261219-porter-service-reorganization-discussion.md#q-021-片方向の種別に渡した-peer_id-の扱い)、[Q-022](261219-porter-service-reorganization-discussion.md#q-022-共通宛先の-group-で個別送信を拒否する戻り値)、[Q-023](261219-porter-service-reorganization-discussion.md#q-023-非ブロッキングの全員送信で空きが足りない場合)、[Q-025](261219-porter-service-reorganization-discussion.md#q-025-片方向-raw-ユニキャストの送信役への通知)、[Q-026](261219-porter-service-reorganization-discussion.md#q-026-group-での個別切断の-api)、[Q-052](261219-porter-service-reorganization-discussion.md#q-052-サイジングの案内を書く文書)、[Q-024](261219-porter-service-reorganization-discussion.md#q-024-ブロッキングの全員送信の部分的な失敗の戻り値)、[Q-058](261219-porter-service-reorganization-discussion.md#q-058-まだ受信していない端局と範囲への全員送信)、[Q-065](261219-porter-service-reorganization-discussion.md#q-065-相手ごとの結果を受け取る引数の置き場所)、[Q-066](261219-porter-service-reorganization-discussion.md#q-066-相手ごとの結果の形と領域)、[Q-067](261219-porter-service-reorganization-discussion.md#q-067-一部の相手だけ失敗した場合の戻り値)、[Q-069](261219-porter-service-reorganization-discussion.md#q-069-raw-ユニキャスト-group-の接続の通知の契機)、[Q-070](261219-porter-service-reorganization-discussion.md#q-070-group-で死活監視を無効にした場合)、[Q-071](261219-porter-service-reorganization-discussion.md#q-071-共通宛先の-group-の経路の通知)、[Q-081](261219-porter-service-reorganization-discussion.md#q-081-raw-でないユニキャスト-group-の全員送信の対象)、[Q-063](261219-porter-service-reorganization-discussion.md#q-063-共通宛先の-group-で送信者を利用側に区別して見せるか)、[Q-088](261219-porter-service-reorganization-discussion.md#q-088-raw-ユニキャスト-group-の全員送信の対象が-0-人の場合)、[Q-091](261219-porter-service-reorganization-discussion.md#q-091-group-で監視の期限を無効にした場合)、[Q-097](261219-porter-service-reorganization-discussion.md#q-097-セッションの更新と切断の前に積んだ送信待ちのデータ)、[Q-104](261219-porter-service-reorganization-discussion.md#q-104-個別切断した相手への送信)、[Q-106](261219-porter-service-reorganization-discussion.md#q-106-未送信のデータを捨てる切断の範囲)、[Q-108](261219-porter-service-reorganization-discussion.md#q-108-証明書方式で鍵を捨てた後の残した未送信のデータ)、[Q-109](261219-porter-service-reorganization-discussion.md#q-109-個別切断した範囲の端局への個別送信の戻り値) |
| [LADR-009](#ladr-009-移行の進め方と文書) | 移行の進め方と文書 | 2026-12-19 | [Q-029](261219-porter-service-reorganization-discussion.md#q-029-片方向-tcp-の構造の載せ替え)、[Q-035](261219-porter-service-reorganization-discussion.md#q-035-旧種別の実装を削除する時期)、[Q-036](261219-porter-service-reorganization-discussion.md#q-036-旧双方向のシーケンス文書の扱い) |
| [LADR-010](#ladr-010-認証と暗号化の方針) | 認証と暗号化の方針 | 2026-12-19 | [Q-030](261219-porter-service-reorganization-discussion.md#q-030-認証と暗号化の方針を決める時期)、[Q-031](261219-porter-service-reorganization-discussion.md#q-031-同じ鍵でのノンスの重複の避け方)、[Q-032](261219-porter-service-reorganization-discussion.md#q-032-証明書方式の-group-への対応時期)、[Q-074](261219-porter-service-reorganization-discussion.md#q-074-事前共有鍵方式のセッション鍵の導出の入力)、[Q-075](261219-porter-service-reorganization-discussion.md#q-075-鍵の導出関数の提供先)、[Q-076](261219-porter-service-reorganization-discussion.md#q-076-raw-ユニキャスト-group-の-dtls-を始める側)、[Q-077](261219-porter-service-reorganization-discussion.md#q-077-証明書と名簿のメンバーの対応)、[Q-078](261219-porter-service-reorganization-discussion.md#q-078-鍵が未確立の相手を含む全員送信)、[Q-079](261219-porter-service-reorganization-discussion.md#q-079-認証中の相手の状態の上限)、[Q-082](261219-porter-service-reorganization-discussion.md#q-082-同じ-id-の複数の端局へ送る系列のノンス)、[Q-084](261219-porter-service-reorganization-discussion.md#q-084-範囲の端局との-dtls-を始める側)、[Q-087](261219-porter-service-reorganization-discussion.md#q-087-メンバー-id-を持たない種別の鍵の導出)、[Q-089](261219-porter-service-reorganization-discussion.md#q-089-証明書の名前の項目と既存の-peer_names-の関係)、[Q-093](261219-porter-service-reorganization-discussion.md#q-093-共有のノンスのカウンターと受信側の再送攻撃の検出の窓)、[Q-101](261219-porter-service-reorganization-discussion.md#q-101-group-の証明書方式の方針を決める範囲)、[Q-103](261219-porter-service-reorganization-discussion.md#q-103-証明書方式での記録とセッションの新旧の検査の時点)、[Q-107](261219-porter-service-reorganization-discussion.md#q-107-期限切れで解放した範囲の端局の古いパケットの再送)、[Q-111](261219-porter-service-reorganization-discussion.md#q-111-解放したセッションの記録の期限の後の再送) |
| [LADR-011](#ladr-011-設計前の確認と検証の方法) | 設計前の確認と検証の方法 | 2026-12-19 | [Q-033](261219-porter-service-reorganization-discussion.md#q-033-設計の前に確かめる未確認点)、[Q-034](261219-porter-service-reorganization-discussion.md#q-034-os-の動作を確かめる手段)、[Q-037](261219-porter-service-reorganization-discussion.md#q-037-検証を行う環境と全体テストの時期)、[Q-038](261219-porter-service-reorganization-discussion.md#q-038-複数ホストの結合テストの範囲)、[Q-039](261219-porter-service-reorganization-discussion.md#q-039-受け入れ条件の出どころ) |
| [LADR-012](#ladr-012-接続と受信の状態の資源の構成) | 接続と受信の状態の資源の構成 | 2026-12-19 | [Q-028](261219-porter-service-reorganization-discussion.md#q-028-tcp-group-の受け付けの並行化)、[Q-055](261219-porter-service-reorganization-discussion.md#q-055-受信の状態をオンデマンドで確保する対象)、[Q-056](261219-porter-service-reorganization-discussion.md#q-056-範囲のメンバーから受け入れる端局の数の上限)、[Q-027](261219-porter-service-reorganization-discussion.md#q-027-ブロードキャスト-group-のソケット構成)、[Q-059](261219-porter-service-reorganization-discussion.md#q-059-ブロードキャスト-group-の経路ごとのソケットの構成)、[Q-080](261219-porter-service-reorganization-discussion.md#q-080-tcp-group-の範囲のメンバーとの接続)、[Q-090](261219-porter-service-reorganization-discussion.md#q-090-自局のアドレスがない経路を開く場合)、[Q-105](261219-porter-service-reorganization-discussion.md#q-105-範囲に入る自局のアドレスが-1-つの経路に-2-つ以上ある場合)、[Q-110](261219-porter-service-reorganization-discussion.md#q-110-渡した-bind-のアドレスが-open-の時点で自局にない場合) |
| [LADR-013](#ladr-013-経路の選択) | 経路の選択 | 2026-12-19 | [Q-072](261219-porter-service-reorganization-discussion.md#q-072-group-の経路の優先グループを評価する単位)、[Q-073](261219-porter-service-reorganization-discussion.md#q-073-共通宛先の-group-の送出経路の選び方) |
| [LADR-014](#ladr-014-cplat-に足す関数の形) | cplat に足す関数の形 | 2026-12-20 | [Q-112](261219-porter-service-reorganization-discussion.md#q-112-cplat-の鍵導出-hkdf-の関数の形)、[Q-113](261219-porter-service-reorganization-discussion.md#q-113-cplat-の自局のインターフェイスのアドレスの列挙の関数の形) |
| [LADR-015](#ladr-015-フェーズ-2-の公開の名前と鍵導出の形式) | フェーズ 2 の公開の名前と鍵導出の形式 | 2026-12-20 | [Q-114](261219-porter-service-reorganization-discussion.md#q-114-フェーズ-2-で追加する公開の型とメンバーの名前)、[Q-115](261219-porter-service-reorganization-discussion.md#q-115-事前共有鍵からセッション鍵を導出する入力のバイト列)、[Q-116](261219-porter-service-reorganization-discussion.md#q-116-group-以外の種別で検索の-api-を呼んだときの戻り値) |
| [LADR-016](#ladr-016-送信のカウンターの上限での鍵の世代の更新) | 送信のカウンターの上限での鍵の世代の更新 | 2026-12-20 | [Q-117](261219-porter-service-reorganization-discussion.md#q-117-送信のカウンターが上限に達したときの新しいセッション)、[Q-118](261219-porter-service-reorganization-discussion.md#q-118-送信のカウンターの上限で鍵を替える方式)、[Q-119](261219-porter-service-reorganization-discussion.md#q-119-送出番号と鍵の世代のワイヤーの形)、[Q-120](261219-porter-service-reorganization-discussion.md#q-120-鍵の世代を進める間隔)、[Q-121](261219-porter-service-reorganization-discussion.md#q-121-世代ごとの鍵の作り方)、[Q-122](261219-porter-service-reorganization-discussion.md#q-122-送出番号の最終の上限に達したときの扱い)、[Q-123](261219-porter-service-reorganization-discussion.md#q-123-認証に失敗したパケットの数の上限の扱い) |
| [LADR-017](#ladr-017-max_peers-の検査の数え方) | max_peers の検査の数え方 | 2026-12-22 | [Q-144](261219-porter-service-reorganization-discussion.md#q-144-自局が分からない設定ファイルの検証での-max_peers-の数え方) |
| [LADR-018](#ladr-018-group-の個別切断の意味) | GROUP の個別切断の意味 | 2026-12-22 | [Q-143](261219-porter-service-reorganization-discussion.md#q-143-個別切断した固定の相手と記録の期限の後に再び接続するか)、[Q-145](261219-porter-service-reorganization-discussion.md#q-145-group-の個別切断の後に再び接続するか)、[Q-146](261219-porter-service-reorganization-discussion.md#q-146-まだ一度も受信していない固定の相手を個別切断したときの戻り値)、[Q-147](261219-porter-service-reorganization-discussion.md#q-147-切断の記録の期限の後に古い-data-を再送される危険を防ぐか)、[Q-158](261219-porter-service-reorganization-discussion.md#q-158-unicast_raw_group-の個別切断を残すか)、[Q-159](261219-porter-service-reorganization-discussion.md#q-159-切断の記録を時間で忘れるか) |
| [LADR-019](#ladr-019-ac-21-の-2-台間の確認の構成) | AC-21 の 2 台間の確認の構成 | 2026-12-22 | [Q-148](261219-porter-service-reorganization-discussion.md#q-148-ac-21-の-2-台間の確認で2-経路の場面をどの構成で判定するか) |
| [LADR-020](#ladr-020-分割したメッセージの続きの印) | 分割したメッセージの続きの印 | 2026-12-22 | [Q-149](261219-porter-service-reorganization-discussion.md#q-149-分割したメッセージの末尾だけが届いたことを見分ける方法) |
| [LADR-021](#ladr-021-送るパケットの大きさの決め方) | 送るパケットの大きさの決め方 | 2026-12-23 | [Q-150](261219-porter-service-reorganization-discussion.md#q-150-既定の最大ペイロード長を-mtu-に収まる値にするか)、[Q-151](261219-porter-service-reorganization-discussion.md#q-151-送るパケットの大きさを-os-の-mtu-に合わせて決めるか)、[Q-152](261219-porter-service-reorganization-discussion.md#q-152-mtu-より大きい-max_payload-を明示した場合の扱い)、[Q-153](261219-porter-service-reorganization-discussion.md#q-153-受け取れる大きさを相手へ知らせる場所)、[Q-154](261219-porter-service-reorganization-discussion.md#q-154-data-の送信中にも-ping-を出すか)、[Q-155](261219-porter-service-reorganization-discussion.md#q-155-相手の値が分からない構成で大きい-max_payload-を使うか)、[Q-156](261219-porter-service-reorganization-discussion.md#q-156-max_payload-を省略したときに自動で広げる上限)、[Q-160](261219-porter-service-reorganization-discussion.md#q-160-raw-の-group-で送る大きさを決める材料)、[Q-162](261219-porter-service-reorganization-discussion.md#q-162-小さい受信者が去った後に送る大きさを戻すか)、[Q-163](261219-porter-service-reorganization-discussion.md#q-163-証明書方式で鍵を確立できない小さい-max_payload-の扱い)、[Q-161](261219-porter-service-reorganization-discussion.md#q-161-片方向の-raw-でも送信中に-ping-を出すか)、[Q-169](261219-porter-service-reorganization-discussion.md#q-169-max_message_size-を超える-1-パケットのメッセージを受け取ったときの扱い)、[Q-170](261219-porter-service-reorganization-discussion.md#q-170-相手に合わせて縮めたときの余りの詰め方) |
| [LADR-022](#ladr-022-raw-の-group-の位置付けと送信の条件) | RAW の GROUP の位置付けと送信の条件 | 2026-12-22 | [Q-058](261219-porter-service-reorganization-discussion.md#q-058-まだ受信していない端局と範囲への全員送信)、[Q-106](261219-porter-service-reorganization-discussion.md#q-106-未送信のデータを捨てる切断の範囲)、対話の指示、[Q-157](261219-porter-service-reorganization-discussion.md#q-157-証明書方式の-raw-の-group-で期限切れの後も送り続けるか) |
| [LADR-023](#ladr-023-group-の本質と-14-種別の性格) | GROUP の本質と 14 種別の性格 | 2026-12-22 | [Q-081](261219-porter-service-reorganization-discussion.md#q-081-raw-でないユニキャスト-group-の全員送信の対象)、対話の指示 |
| [LADR-024](#ladr-024-raw-の追い越しへの待ち合わせ) | RAW の追い越しへの待ち合わせ | 2026-12-23 | [Q-161](261219-porter-service-reorganization-discussion.md#q-161-片方向の-raw-でも送信中に-ping-を出すか)、[Q-164](261219-porter-service-reorganization-discussion.md#q-164-raw-の追い越しへの待ち合わせを既定で有効にするか)、[Q-165](261219-porter-service-reorganization-discussion.md#q-165-待っても欠番が届かないときに待たせていたデータを渡すか)、[Q-166](261219-porter-service-reorganization-discussion.md#q-166-最後のデータが届かないまま終了の知らせが届いたときに待つ長さ)、[Q-167](261219-porter-service-reorganization-discussion.md#q-167-最後のデータが失われたことを利用側へ知らせるか) |
| [LADR-025](#ladr-025-1-対-1-の種別での相手の再起動の通知) | 1 対 1 の種別での相手の再起動の通知 | 2026-12-23 | [Q-168](261219-porter-service-reorganization-discussion.md#q-168-1-対-1-の種別で相手の再起動を利用側へ通知するか) |
| [LADR-026](#ladr-026-開けない経路を残す先) | 開けない経路を残す先 | 2026-12-24 | [Q-171](261219-porter-service-reorganization-discussion.md#q-171-開けない経路を残す先) |

## LADR-001 前提と互換性の方針

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

再編成でどこまで互換性を保つかを決める必要がありました。

### 得られた事実

- [Q-001](261219-porter-service-reorganization-discussion.md#q-001-リポジトリの外の利用者の有無) で、リポジトリの外に porter の利用者はいないと回答されました。

### 決定

- 閉域網の既知のノードで構成するシステムの内部通信基盤として、理想の形を目指します。
- ABI、公開 API、設定、パケット形式は、この観点で破壊的に見直します。互換性のための旧名の受け入れや番号の維持は行いません。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 12:27 | [Q-001](261219-porter-service-reorganization-discussion.md#q-001-リポジトリの外の利用者の有無) | A | 閉域網の既知のノードで構成するシステムの内部通信基盤として理想形を目指し、ABI も破壊的に見直す | 決定の全体 |

## LADR-002 案件の範囲とフェーズ

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

再編成は 8 フェーズに及ぶため、この案件の範囲と、フェーズの区切りと順序を決める必要がありました。

### 得られた事実

- アドバイザリの「フェーズ分けの案」がフェーズ 0 から 7 を示しています。

### 決定

- この案件では、全体の方針を決め、フェーズ 1 から 3 (`unicast_raw_group` まで) を実装します。
- フェーズ 4 以降は、フェーズごとに 1 案件に分けます。
- フェーズ 5 は 5a と 5b に分け、アドバイザリの区切りを採用します。
- フェーズ 1 (判定関数への置き換え) は、動作を変えない独立した変更として先に行います。
- UDP の GROUP を先に実装し、TCP はその後にします。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 12:27 | [Q-002](261219-porter-service-reorganization-discussion.md#q-002-この案件で実装まで進める範囲) | A | なし | 範囲 |
| 2026-12-19 12:27 | [Q-003](261219-porter-service-reorganization-discussion.md#q-003-後続の案件の分け方) | A | なし | 後続の分け方 |
| 2026-12-19 12:27 | [Q-004](261219-porter-service-reorganization-discussion.md#q-004-フェーズの区切りの採否) | A | なし | 区切り |
| 2026-12-19 12:27 | [Q-005](261219-porter-service-reorganization-discussion.md#q-005-判定関数への置き換えの先行) | A | なし | 判定関数の先行 |
| 2026-12-19 12:27 | [Q-006](261219-porter-service-reorganization-discussion.md#q-006-udp-と-tcp-の実装順) | A | なし | UDP を先 |

## LADR-003 通信種別と役割の名前と番号

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

新しい通信種別と役割の名前、列挙値の番号、公開の時期、旧名の扱いを決める必要がありました。

### 得られた事実

- 列挙値の番号はパケットに載らず、設定ファイルは名前で指定します (`prod/include/porter/porter_type.h:341-360`)。設定の適用先のマスクは `1U << 番号` の 32 ビット値です。

### 決定

- 役割は `POTR_ROLE_MEMBER` (値 3) と `POTR_CONFIG_ROLE_MEMBER` (0x4) にします。
- 通信種別の番号は、片方向を 1 から 7 (`unicast_raw` 1、`multicast_raw` 2、`broadcast_raw` 3、`unicast` 4、`multicast` 5、`broadcast` 6、`tcp` 7) とし、GROUP を 11 から 17 (`unicast_raw_group` 11、`multicast_raw_group` 12、`broadcast_raw_group` 13、`unicast_group` 14、`multicast_group` 15、`broadcast_group` 16、`tcp_group` 17) とします。8 から 10 は使いません。
- 番号と名前は全 14 種分を設計で決め、公開ヘッダーと設定には実装したフェーズで追加します。
- 旧種別の名前は表から外し、ほかの未知の値と同じ設定の誤りにします。
- 移行の間は現行の番号 (`unicast_bidir` 7、`unicast_bidir_n1` 8、`tcp` 9、`tcp_bidir` 10) を保ち、旧種別をすべて削除するフェーズで `tcp` を 7 に変えます。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 12:27 | [Q-007](261219-porter-service-reorganization-discussion.md#q-007-未実装の通信種別の公開時期) | A | 利用者はまだいないので、どのようにしてもかまわない | 公開の時期 |
| 2026-12-19 12:27 | [Q-009](261219-porter-service-reorganization-discussion.md#q-009-役割の列挙子の名前) | A | なし | 役割の名前 |
| 2026-12-19 12:27 | [Q-010](261219-porter-service-reorganization-discussion.md#q-010-通信種別の列挙値の番号) | D | 片方向が 1〜7、GROUP が 11〜17 | 番号 |
| 2026-12-19 12:27 | [Q-011](261219-porter-service-reorganization-discussion.md#q-011-旧設定名を読み込んだ場合の扱い) | A | なし | 旧名 |
| 2026-12-19 19:48 | [Q-083](261219-porter-service-reorganization-discussion.md#q-083-移行の間の通信種別の番号) | A | なし | 移行の間の番号 |

## LADR-004 GROUP の設定の書式

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

GROUP のポートとメンバーの書き方を決める必要がありました。

### 得られた事実

- 現行の設定の値にオブジェクトはなく、入れ子は文字列の配列 (`pinned_certs`、`peer_names`) だけです。

### 決定

- GROUP は `port` を使い、GROUP に `dst_port` と `src_port` を書くと誤りにします。
- `members` はメンバー ID をキーにしたオブジェクトで書きます。
- マルチキャストとブロードキャストの GROUP でも `members` を必須にします。
- マルチキャストとブロードキャストの GROUP の `members` にも、ユニキャストと同じ書式で、ID と経路ごとのアドレス (範囲を含む) を書きます。
- 名簿の 2 つのメンバーのアドレス (範囲を含む) が同じ経路で重なっても、設定の誤りにしません。重なりのために自局のメンバー ID を自動で決められない局は、ID を明示して開きます。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 12:27 | [Q-012](261219-porter-service-reorganization-discussion.md#q-012-group-のポートの設定キー) | A | なし | ポート |
| 2026-12-19 12:27 | [Q-013](261219-porter-service-reorganization-discussion.md#q-013-メンバー定義の書式) | A | なし | 書式 |
| 2026-12-19 12:27 | [Q-020](261219-porter-service-reorganization-discussion.md#q-020-マルチキャストとブロードキャストの-group-の参加者の列挙) | B | Q-019 のルールと合わせれば、列挙を必須とすると自然 | マルチキャストとブロードキャストの列挙 |
| 2026-12-19 16:14 | [Q-045](261219-porter-service-reorganization-discussion.md#q-045-名簿のアドレスの範囲の重なり) | A | なし | 範囲の重なり |
| 2026-12-19 16:14 | [Q-046](261219-porter-service-reorganization-discussion.md#q-046-マルチキャストとブロードキャストの-group-の名簿の中身) | A | なし | マルチキャストとブロードキャストの名簿 |

## LADR-005 自局のメンバー ID の渡し方

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

全参加者が同じ定義を読むため、開くときに自局を指定する方法を決める必要がありました。

### 得られた事実

- 現行の `potr_service_open` と `potr_service_open_from_config` には、自局を渡す引数がありません (`test/src/libporter/exportTest/exportTest.cc:17-22`)。
- cplat には、自局のネットワーク インターフェイスのアドレスを列挙する関数がありません。

### 決定

- `potr_service_open` と `potr_service_open_from_config` に `member_id` の引数を足します。
- サービスの定義と環境から自局のメンバー ID が一意に決まる場合に、それを返す API を、定義を渡す形と設定ファイルを渡す形の 2 つ足します。利用側は、その結果を open 関数に渡せます。ID を明示して開く使い方も残します。
- 自動で決める API は、自局のインターフェイスのアドレスを一覧にし、いずれかの経路のアドレス (範囲を含む) が一致するメンバーがちょうど 1 つの場合に、その ID を返します。一致するメンバーが 0 個または 2 個以上なら失敗します。
- 名簿は静的です。名簿にない ID の局は受け入れません。
- メンバーのアドレスに範囲 (CIDR) を書けます。範囲で書いたメンバーには ID を 1 つだけ割り当てます (キーがその ID)。範囲の中の端局は、受信して認識した時点で受け入れます。
- porter は、ピアをヘッダーのメンバー ID とセッションの値の組で区別します。端局のアドレスは、経路ごとの属性として、送信元のアドレスから学びます。範囲で書いたメンバーの端局が複数の経路で送ってきても、この組で同じ局と判断します。
- `peer_id` は、porter が端局 (ピア) ごとに割り当てる値です。固定のアドレスのメンバーの `peer_id` は、サービスを開いた時点で割り当て、送受信の有無にかかわらず変えません。`peer_id` の引き方は、次の項目のとおりです。
- メンバー ID から `peer_id` を引く API (固定のアドレスのメンバーだけ)、端局のアドレスから `peer_id` を引く API、`peer_id` からメンバー ID と端局のアドレスを引く API を用意します。
- まだ受信していない範囲の端局のアドレスを渡した場合は `POTR_ERR_NOT_FOUND` を返します。範囲の端局のピアは、受信したときだけ作ります。
- 範囲の端局が新しいセッションで送ってきた場合、同じメンバー ID で、送信元のアドレスが前のピアのいずれかの経路のアドレスと一致すれば、同じピアのセッションの更新とし、`peer_id` を変えません。どの経路に最初に届いたかは問いません。セッションの更新では、そのピアの `POTR_EVENT_DISCONNECTED` と `POTR_EVENT_CONNECTED` を通知します。
- 範囲の端局のピアは切断で解放し、受信の状態、`max_peers` の枠、全員送信の対象から外します (RAW の欠番と満杯による切断を除く。下記)。再び届いたら新しいピアとして受け入れます。固定のメンバーはピアと `peer_id` を残し、受信の状態だけを解放します。
- 解放した範囲の端局の `peer_id` は再利用しません。`potr_peer_id` は 64 ビットにし (予約値は `POTR_PEER_NA` 0 と `POTR_PEER_ALL` `UINT64_MAX`)、上限で折り返す規則 (予約値と使用中の値を飛ばす) は現行のまま残します。
- セッションの新旧は、(開始時刻の秒、ナノ秒、乱数) の辞書順で判定し、既知のセッションより小さいものは破棄します。時計が戻った直後の再起動は、監視の期限の後に回復します (`config.md` に記載)。
- 解放したセッションの (メンバー ID、セッション) は、受け取った最大の番号とともに固定長の記録に残します。FIN の後の監視の期限の間は、そのセッションのパケットを破棄し、その後は、最大の番号より大きいパケットだけを受け入れます (LADR-018)。新しいセッションは受け入れます (記録の対象は下記)。
- 範囲のアドレスは論理的な端局を表します。アドレスを別の機器へ持ち替えた場合 (HA 構成など) は、同じ端局の再起動として `peer_id` を引き継ぎ、切断と接続を通知します (`config.md` に記載。引き継ぐ条件は下記の FIN の後の決定)。
- RAW の GROUP で、受信ウィンドウの満杯や欠番の待機期限の超過による切断では、固定の相手も範囲の端局もピアと `peer_id` を残します。受信の状態は作り直さず、届かない欠番だけを飛ばし、その位置で切断と接続を続けて通知してから、待たせたデータを渡します (LADR-024)。解放したセッションの記録は作りません。
- 切断した相手から受け取った最大の番号の記録は、[LADR-018](#ladr-018-group-の個別切断の意味) で定めます。
- 固定の相手にも、同じ記録の規則を当てはめます。ピアと `peer_id` は残したままです。新しいセッションに加えて、同じセッションでも、上記の条件を満たすパケットで再び接続します (LADR-018)。固定の相手の記録はピアに 1 つ持ち、記録の枠を使いません。
- FIN で解放した範囲の端局が同じアドレスで再起動した場合は、`peer_id` を引き継がず、新しい `peer_id` で接続を通知します。引き継ぐ条件 (前のピアが未解放で、学んだアドレスから、より新しいセッション) を `config.md` に書きます。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 12:27 | [Q-014](261219-porter-service-reorganization-discussion.md#q-014-自局のメンバー-id-を渡す-api-の形) | A | 環境から一意に決まる場合はそれを返す API を追加し、開く API に渡せるようにする。明示と自動選択の両方を満たす | 引数の追加と、自動で決める API |
| 2026-12-19 12:27 | [Q-015](261219-porter-service-reorganization-discussion.md#q-015-メンバー-id-と-peer_id-の関係) | A | なし | peer_id |
| 2026-12-19 12:41 | [Q-040](261219-porter-service-reorganization-discussion.md#q-040-cidr-を書いたメンバーの意味) | B | B を想定している。大きな問題があり採用が困難なら教えてほしい | 範囲のアドレスごとに別々の ID |
| 2026-12-19 15:58 | [Q-044](261219-porter-service-reorganization-discussion.md#q-044-自局のメンバー-id-を自動で決める照合の規則) | B | 経路が複数あり、1 つの NIC の故障でアドレスが割り当たらないと、全経路の一致では定まらない。自局のアドレスと一致するメンバーは原則 1 つなので、その 1 つを返せばよい | 自動で決める照合の規則 |
| 2026-12-19 16:14 | [Q-047](261219-porter-service-reorganization-discussion.md#q-047-範囲で書いたメンバーの-id-の書き方) | D | 範囲に対応する ID は 1 つにしたい。porter の内部では ID と端局のアドレスの組でピアを区別したい。認識できた端末からバッファーを確保する (範囲以外にも有効としてよい) | 未反映 ([Q-053](261219-porter-service-reorganization-discussion.md#q-053-範囲で書いたメンバーの-id-とピアの区別の方法の転換) で転換を確認中) |
| 2026-12-19 16:33 | [Q-053](261219-porter-service-reorganization-discussion.md#q-053-範囲で書いたメンバーの-id-とピアの区別の方法の転換) | A | なし | 範囲に ID を 1 つ、ピアを ID と端局のアドレスの組で区別 (Q-040 の決定を置き換え) |
| 2026-12-19 16:33 | [Q-047](261219-porter-service-reorganization-discussion.md#q-047-範囲で書いたメンバーの-id-の書き方) | D (Q-053 で確定) | 範囲に対応する ID は 1 つ。ID と端局のアドレスの組でピアを区別。認識できた端末からバッファーを確保 | 範囲のメンバーのキー |
| 2026-12-19 16:33 | [Q-019](261219-porter-service-reorganization-discussion.md#q-019-udp-ユニキャスト-group-の動的な加入) | C (Q-053 で確定) | 原則は静的な名簿で、CIDR を許容。対向先が ID に加えて自 IP を持たないと識別できない | 静的な名簿と範囲の端局の受け入れ |
| 2026-12-19 16:33 | [Q-054](261219-porter-service-reorganization-discussion.md#q-054-端局の組で区別するピアの-peer_id) | A | 送信先の IP アドレスから端局ごとの値を返す API で値を得て送信すると理解。CIDR を使わないなら、メンバー ID と端局ごとの値は送受信をしていなくても一意に定まる | peer_id (Q-015 の決定を置き換え) |
| 2026-12-19 18:23 | [Q-057](261219-porter-service-reorganization-discussion.md#q-057-範囲で書いたメンバーの端局の経路をまたいだ対応) | A | 他の選択でも、ピアの識別をメンバー ID とセッションの組にしたため、A が自然だろう | ピアの区別をメンバー ID とセッションの組に変更し、端局のアドレスは経路ごとの属性にする |
| 2026-12-19 19:06 | [Q-060](261219-porter-service-reorganization-discussion.md#q-060-送信先を指定するための-peer_id-の引き方) | A、B、C | なし | peer_id の引き方の 3 つの API |
| 2026-12-19 19:06 | [Q-061](261219-porter-service-reorganization-discussion.md#q-061-まだ受信していない範囲の端局のアドレスを指定した場合) | A | なし | 未受信の範囲の端局は POTR_ERR_NOT_FOUND |
| 2026-12-19 19:06 | [Q-068](261219-porter-service-reorganization-discussion.md#q-068-範囲の端局が新しいセッションで送ってきた場合) | A | ここでいうアドレスは、ピアを構成するどのパスのアドレスでもセッションを特定できること (マルチパスのパケット到達順は保証されないための注意) | 範囲の端局のセッションの更新 |
| 2026-12-19 20:41 | 最終仕様の Fable による検証 | なし | なし | [Q-068](261219-porter-service-reorganization-discussion.md#q-068-範囲の端局が新しいセッションで送ってきた場合) の選択肢 A の内容 (セッションの更新で切断と接続を通知する) を決定に書き足し (記載の漏れ) |
| 2026-12-19 20:48 | [Q-085](261219-porter-service-reorganization-discussion.md#q-085-切断した範囲の端局のピアの扱い) | A | なし | 切断したピアの扱い |
| 2026-12-19 20:48 | [Q-086](261219-porter-service-reorganization-discussion.md#q-086-解放した-peer_id-の再利用) | A | 値の型の上限に達した場合、例外的にローテーションして最古の値を再利用する実装を想起している。ただし、利用側が保持していた値が、知らないうちに別の端局を指す可能性があるので、これをどのように回避するのか検討すること | 解放した peer_id を再利用しない |
| 2026-12-19 20:54 | [Q-092](261219-porter-service-reorganization-discussion.md#q-092-peer_id-の値の上限に達した場合の扱い) | A | porter の再利用関連の値で、ほかに問題になりそうなものはないか、いまいちど確認してください | peer_id を 64 ビットにする |
| 2026-12-19 21:06 | [Q-094](261219-porter-service-reorganization-discussion.md#q-094-開始時刻の小さい新しいセッションの扱い) | A | なし | セッションの新旧の判定を残す |
| 2026-12-19 21:06 | [Q-095](261219-porter-service-reorganization-discussion.md#q-095-解放した範囲の端局のセッションから遅れて届いたパケット) | A | なし | 解放したセッションの記録 |
| 2026-12-19 21:06 | [Q-096](261219-porter-service-reorganization-discussion.md#q-096-範囲のアドレスが別の端局へ割り当て直された場合) | A | 閉域網では、IP アドレスを個別に割り当てることが多い。また、論理的に HA 構成の解決のためにある IP アドレスを別のサーバーに持ち替えることも考えられる。これらを総合すると、A がよい。 | アドレスの持ち替えは同じ端局の再起動 |
| 2026-12-19 21:24 | [Q-098](261219-porter-service-reorganization-discussion.md#q-098-raw-の欠番と満杯による切断での範囲の端局の扱い) | A | なし | 欠番と満杯の切断ではピアを残す |
| 2026-12-19 21:24 | [Q-099](261219-porter-service-reorganization-discussion.md#q-099-解放したセッションの記録の対象と期限) | A | なし | 記録の対象と期限 |
| 2026-12-19 21:24 | [Q-100](261219-porter-service-reorganization-discussion.md#q-100-固定の相手の個別切断と-fin-の後の同じセッション) | A | なし | 固定の相手にも記録の規則 |
| 2026-12-19 21:24 | [Q-102](261219-porter-service-reorganization-discussion.md#q-102-fin-を送ってからのアドレスの持ち替え) | A | 正常終了したら引き継がなくてよいと思う。引き継いだとしても、ご接続にはならない。程度の引継ぎの同期になるのだろう。 | FIN の後は引き継がない |
| 2026-12-19 21:35 | 最終仕様の改訂部分の Fable による検証 | なし | なし | Q-085 と Q-096 の項目に、後の決定 (Q-098、Q-102) の条件への参照を書き足し (記載の整合) |

## LADR-006 送信者の識別

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

GROUP で送信者を識別し、自局から戻ったデータを見分ける方法を決める必要がありました。

### 得られた事実

- 現行のヘッダー (88 バイト) には、送信者を表す項目がセッションしかありません (`prod/include/porter/porter_type.h:341-360`)。

### 決定

- ヘッダーにメンバー ID を足し、プロトコルの版を上げます。
- porter が受信時に、ヘッダーのメンバー ID とセッションの値 (開始時刻の秒とナノ秒、乱数の識別子) の組を自局のものと照合し、一致したデータを自局から戻ったデータとして破棄します。範囲で書いたメンバーに自局が含まれ、ほかの局と同じメンバー ID になる場合も、この照合で区別します。
- パケットに自局のアドレスを載せません。受信では、送信元のアドレスが、ヘッダーのメンバー ID のメンバーの、受信した経路のアドレスと一致するか (範囲で書いたメンバーは、その範囲に含まれるか) を照合し、一致しなければ破棄します。
- 同じホストに複数の参加者を置く構成は、参加者ごとに別のアドレスを使う場合だけ対応します。同じ GROUP への参加は、原則として 1 台につき 1 プロセスを想定します。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 12:27 | [Q-016](261219-porter-service-reorganization-discussion.md#q-016-送信者の識別方法とパケット形式) | A | なし | ヘッダー |
| 2026-12-19 12:27 | [Q-017](261219-porter-service-reorganization-discussion.md#q-017-自局から戻ったデータの除外方法) | A | なし | 自局の破棄 |
| 2026-12-19 12:27 | [Q-018](261219-porter-service-reorganization-discussion.md#q-018-同一ホストの複数参加者の対応範囲) | A | 原則 1 台 1 プロセス。試験用の構成も考えて A を容認 | 同一ホスト |
| 2026-12-19 12:41 | [Q-041](261219-porter-service-reorganization-discussion.md#q-041-cidr-のメンバーの実際のアドレスの知り方) | A | なし | パケットにアドレスを載せず、送信元のアドレスを照合する |
| 2026-12-19 17:59 | [Q-062](261219-porter-service-reorganization-discussion.md#q-062-範囲のメンバーに自局が含まれる場合の自局から戻ったデータの照合) | B | IP でも問題なさそうだが、各送信者がつけるセッションの値がユニークであれば、そちらのほうが確実に自身の送信情報と判断できそうだ | 選択と補足の向きが異なるため、Q-064 で確認 |
| 2026-12-19 17:59 | [Q-064](261219-porter-service-reorganization-discussion.md#q-064-自局から戻ったデータの照合の鍵の確定) | A | なし | 自局から戻ったデータの照合を、メンバー ID とセッションの値の組に変更 |
| 2026-12-19 20:41 | 最終仕様の Fable による検証 | なし | なし | 範囲のメンバーの送信元の照合の表現を、Q-053 の転換後の内容 (範囲に含まれるか) に改める (記載の誤り) |

## LADR-007 資源の削減効果の合否基準

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

資源の削減効果を、どの数で合否にするかを決める必要がありました。

### 得られた事実

- アドバイザリの資源の試算は、定義とソースからの計算で、実測値はありません。

### 決定

- 構成から決まる数 (ハンドル、ポート、ソケット、スレッド) が設計どおりであることを合否にし、メモリは測定値を記録するだけにします。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 12:27 | [Q-008](261219-porter-service-reorganization-discussion.md#q-008-資源の削減効果の合否基準) | A | なし | 合否基準 |

## LADR-008 送信の検査と戻り値と通知

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

GROUP の導入で、`peer_id` の扱い、拒否の戻り値、全員送信の空きの不足、片方向の送信役への通知、個別切断の対象を決める必要がありました。

### 得られた事実

- 現行は N:1 のサーバー以外で `peer_id` を読まずに送信します (`prod/libsrc/porter/api/potr_service_send.c:729-730`)。
- 現行の非ブロッキングの全員送信は、全ピア分の空きがなければ 1 件も登録せず `POTR_ERR_FULL` を返します (`potr_service_send.c:425-463`)。
- porter の正本の文書に、サイジングを案内する文書はありません。

### 決定

- 片方向の種別では、`peer_id` に `POTR_PEER_NA` と `POTR_PEER_ALL` だけを受け付け、ほかは `POTR_ERR_INVALID_ARGUMENT` で拒否します。
- マルチキャストとブロードキャストの GROUP で `POTR_PEER_ALL` 以外を指定した個別送信は、`POTR_ERR_UNSUPPORTED` を返します。
- 非ブロッキングの全員送信で全員分の空きがなければ、だれにも送らずに `POTR_ERR_FULL` を返します。この状態が起きないように、サイジングの案内の文書で案内します。
- 片方向の RAW ユニキャストの送信役には通知を出さず、コールバックを登録できないままにします。
- 個別切断の API は、`unicast_group` と `tcp_group` で使えるようにします。`unicast_raw_group` では使えません ([LADR-018](#ladr-018-group-の個別切断の意味))。
- マルチキャストとブロードキャストの GROUP でも、受信の通知に端局ごとの `peer_id` を付け、端局ごとに `POTR_EVENT_CONNECTED` と `POTR_EVENT_DISCONNECTED` を通知します。通知の規則は全種別で同じです。

- サイジング (送信のキュー、ウィンドウ、参加者の数の決め方) の案内は、新しい文書 `docs/sizing.md` に書き、`config.md` と `api.md` から参照します。この案件では `unicast_raw_group` までの内容を書きます。
- `unicast_raw_group` の全員送信では、固定のメンバーには受信の状況にかかわらず常に送り、範囲の端局は認識済みのものだけに送ります。範囲の端局は、開いた直後から PING で自局を知らせます。
- `potr_service_send` に、相手ごとの結果を受け取る、省略できる (NULL を渡せる) 出力の引数を足します。利用側が配列と要素数を渡し、porter は全員分の件数を返して、入る分だけ `peer_id` と結果のコードの組で埋めます。
- ブロッキングの全員送信で一部の相手だけ失敗した場合は、一部の失敗を表す専用のコードを返し、全員が失敗した場合は最初の失敗のコードを返します。
- `unicast_raw_group` では、相手から有効な PING または DATA を 1 回受信した時点で、その相手の `POTR_EVENT_CONNECTED` を通知します。
- GROUP の種別では、`health_interval` の `disabled` を設定の誤りとし、open で拒否します。
- マルチキャストとブロードキャストの GROUP でも、相手ごとに `peer_id` を付けて経路の通知 (`POTR_EVENT_PATH_CONNECTED` と `POTR_EVENT_PATH_DISCONNECTED`) を出します。
- `unicast_group` の全員送信は、`unicast_raw_group` と同じ対象にします ([LADR-023](#ladr-023-group-の本質と-14-種別の性格))。`tcp_group` の全員送信は、呼び出し時点で接続済みの相手だけを対象にします。
- `unicast_raw_group` の全員送信で送る相手が 0 人なら `POTR_ERR_DISCONNECTED` を返します。
- GROUP の種別では、`health_timeout` の `disabled` も設定の誤りとし、open で拒否します。`health_timeout` が `health_interval` 以下の場合も、周期ごとに期限切れを繰り返すため拒否します。
- 切断とセッションの更新の時点で、その相手宛ての未送信のデータを捨てます (全員送信で積んだデータは、その相手の分だけ。捨てる切断の範囲は下記)。
- 個別切断した相手には、記録がある間、全員送信も PING も送りません (`unicast_group` と `tcp_group`)。
- 未送信のデータを捨てるのは、セッションの更新、FIN、個別切断、範囲の端局の解放 (期限切れを含む)、TCP の切断のときです。UDP ユニキャストの固定の相手の期限切れと、欠番と満杯による切断では、認証の方式によらず捨てません (LADR-022、LADR-023)。
- 証明書方式では、鍵を捨てる切断 (セッションの更新、FIN、範囲の端局の解放) で、その相手宛ての未送信のデータも捨てます。ブロッキングの送信の結果は、その相手の分が `POTR_ERR_DISCONNECTED` です。固定の相手の期限切れでは、鍵も未送信のデータも残します (LADR-022)。
- 個別切断した相手への個別送信の戻り値は、固定の相手では `POTR_ERR_DISCONNECTED`、範囲の端局ではピアを解放済みのため `POTR_ERR_NOT_FOUND` です (`unicast_group` と `tcp_group`)。解放したセッションの記録には `peer_id` を持たせません。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 15:04 | [Q-021](261219-porter-service-reorganization-discussion.md#q-021-片方向の種別に渡した-peer_id-の扱い) | A | なし | 片方向の peer_id の検査 |
| 2026-12-19 15:04 | [Q-022](261219-porter-service-reorganization-discussion.md#q-022-共通宛先の-group-で個別送信を拒否する戻り値) | A | なし | 共通宛先の個別送信の拒否 |
| 2026-12-19 15:04 | [Q-023](261219-porter-service-reorganization-discussion.md#q-023-非ブロッキングの全員送信で空きが足りない場合) | A | サイジングの設計の文書で、この問題が起きないように案内することとセットになる | 空きの不足とサイジングの案内 |
| 2026-12-19 15:04 | [Q-025](261219-porter-service-reorganization-discussion.md#q-025-片方向-raw-ユニキャストの送信役への通知) | A | なし | 送信役への通知 |
| 2026-12-19 15:04 | [Q-026](261219-porter-service-reorganization-discussion.md#q-026-group-での個別切断の-api) | A | なし | 個別切断の対象 |
| 2026-12-19 17:27 | [Q-063](261219-porter-service-reorganization-discussion.md#q-063-共通宛先の-group-で送信者を利用側に区別して見せるか) | A | なし | 共通宛先の GROUP の送信者ごとの通知 |
| 2026-12-19 18:23 | [Q-052](261219-porter-service-reorganization-discussion.md#q-052-サイジングの案内を書く文書) | A | なし | サイジングの案内の文書 |
| 2026-12-19 19:06 | [Q-024](261219-porter-service-reorganization-discussion.md#q-024-ブロッキングの全員送信の部分的な失敗の戻り値) | C | 送信 API の out 変数で相手ごとの結果を返すのが望ましい。成功したピアと失敗したピアを知れることが広い意味で要件。out 変数は省略可能であるべき | Q-065 から Q-067 で確定 |
| 2026-12-19 19:06 | [Q-058](261219-porter-service-reorganization-discussion.md#q-058-まだ受信していない端局と範囲への全員送信) | A | なし | 未受信の端局と範囲への全員送信 |
| 2026-12-19 19:06 | [Q-065](261219-porter-service-reorganization-discussion.md#q-065-相手ごとの結果を受け取る引数の置き場所) | A | なし | 結果の引数を potr_service_send に足す |
| 2026-12-19 19:06 | [Q-066](261219-porter-service-reorganization-discussion.md#q-066-相手ごとの結果の形と領域) | A | なし | 結果の形と領域 |
| 2026-12-19 19:06 | [Q-067](261219-porter-service-reorganization-discussion.md#q-067-一部の相手だけ失敗した場合の戻り値) | B | なし | 一部の失敗の戻り値 |
| 2026-12-19 19:13 | 対話 (ユーザーの指摘) | なし | 前提のプロトコルを明記したほうがよい。broadcast と multicast は対象外 | 未認識の端局への全員送信の規則の対象を、ユニキャストの GROUP と明記 |
| 2026-12-19 19:33 | [Q-069](261219-porter-service-reorganization-discussion.md#q-069-raw-ユニキャスト-group-の接続の通知の契機) | A | なし | RAW ユニキャスト GROUP の接続の通知の契機 |
| 2026-12-19 19:33 | [Q-070](261219-porter-service-reorganization-discussion.md#q-070-group-で死活監視を無効にした場合) | A | なし | GROUP の死活監視の無効化の拒否 |
| 2026-12-19 19:33 | [Q-071](261219-porter-service-reorganization-discussion.md#q-071-共通宛先の-group-の経路の通知) | A | 参加者が多いと通知が増えるが、接続に関する状態通知は不要なら受け取ったアプリケーションが無視すればよく、基盤としての必要な外部仕様を具備しておくことが優先される。 | 共通宛先の GROUP の相手ごとの経路の通知 |
| 2026-12-19 19:43 | 最終仕様の下書きの照合 | なし | なし | 未認識の端局への全員送信の規則の対象を `unicast_raw_group` に改め、`unicast_group` の対象を Q-081 で確認 (エージェントが対象に `unicast_group` を含めたのは記載の誤り) |
| 2026-12-19 19:48 | [Q-081](261219-porter-service-reorganization-discussion.md#q-081-raw-でないユニキャスト-group-の全員送信の対象) | A | なし | unicast_group の全員送信は接続済みの相手だけ |
| 2026-12-19 20:48 | [Q-088](261219-porter-service-reorganization-discussion.md#q-088-raw-ユニキャスト-group-の全員送信の対象が-0-人の場合) | A | なし | 対象が 0 人の戻り値 |
| 2026-12-19 20:48 | [Q-091](261219-porter-service-reorganization-discussion.md#q-091-group-で監視の期限を無効にした場合) | A | なし | 監視の期限の無効化の拒否 |
| 2026-12-19 21:06 | [Q-097](261219-porter-service-reorganization-discussion.md#q-097-セッションの更新と切断の前に積んだ送信待ちのデータ) | A | なし | 切断の前に積んだ送信待ちを捨てる |
| 2026-12-19 22:20 | [Q-104](261219-porter-service-reorganization-discussion.md#q-104-個別切断した相手への送信) | A | なし | 個別切断した相手に送らない |
| 2026-12-19 22:20 | [Q-106](261219-porter-service-reorganization-discussion.md#q-106-未送信のデータを捨てる切断の範囲) | A | なし | 未送信のデータを捨てる切断の範囲 |
| 2026-12-19 22:38 | [Q-108](261219-porter-service-reorganization-discussion.md#q-108-証明書方式で鍵を捨てた後の残した未送信のデータ) | A | なし | 証明書方式では鍵を捨てる切断で未送信のデータも捨てる |
| 2026-12-19 22:38 | [Q-109](261219-porter-service-reorganization-discussion.md#q-109-個別切断した範囲の端局への個別送信の戻り値) | A | なし | 個別切断した範囲の端局は POTR_ERR_NOT_FOUND |

## LADR-009 移行の進め方と文書

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

旧種別から GROUP への移行で、片方向 TCP の構造、旧種別の削除の時期、旧双方向のシーケンス文書の扱いを決める必要がありました。

### 得られた事実

- この案件の範囲はフェーズ 1 から 3 (`unicast_raw_group` まで) です (LADR-002)。
- 現行のシーケンスの文書は、データ (`docs/sequence-data.md`)、ヘルス チェック (`docs/sequence-health.md`)、TCP (`docs/sequence-tcp.md`)、双方向 (`docs/sequence-bidir.md`) に分かれています。

### 決定

- 片方向の `tcp` は、TCP GROUP と同じ構造 (相手が 1 人の特別な場合) に載せ替え、TCP の処理を 1 系統にします。TCP GROUP を扱う後続の案件で行います。
- 旧 3 種の実装と分岐は、移行先の種別ができたフェーズの中で削除します。
- `docs/sequence-bidir.md` は、GROUP のシーケンスの文書として書き直し、ファイル名も変えます。ほかの文書からのリンクは同じ変更で直します。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 15:58 | [Q-029](261219-porter-service-reorganization-discussion.md#q-029-片方向-tcp-の構造の載せ替え) | A | なし | 片方向 TCP の載せ替え |
| 2026-12-19 15:58 | [Q-035](261219-porter-service-reorganization-discussion.md#q-035-旧種別の実装を削除する時期) | A | なし | 旧種別の削除の時期 |
| 2026-12-19 15:58 | [Q-036](261219-porter-service-reorganization-discussion.md#q-036-旧双方向のシーケンス文書の扱い) | A | なし | シーケンス文書 |

## LADR-010 認証と暗号化の方針

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

GROUP では複数の送信者が同じ設定を使うため、認証と暗号化の方針、同じ鍵でのノンスの重複の避け方、証明書方式への対応時期を決める必要がありました。

### 得られた事実

- 現行の 10 種は、すべて証明書方式を指定できます (`auth` の適用先が全種別、`prod/libsrc/porter/protocol/config_schema.c:157`)。
- 証明書方式のソース (`security/certificate.c`、`security/potr_auth.c`) は、まだ読んでいません (U-08)。

### 決定

- 事前共有鍵方式と証明書方式の 2 つについて、全 GROUP の方針をこの案件の設計で決めます。
- 事前共有鍵方式では、セッションごとに鍵を導出し、全種別に適用して、プロトコルの版を上げます。パケット形式の変更 (LADR-006) と版を上げる機会を 1 回にまとめます。
- 証明書方式は、各 GROUP の種別を実装するフェーズで同時に対応します。
- 事前共有鍵方式のセッション鍵は、版、サービス ID、送信者のメンバー ID とセッション、宛先 (個別の系列は宛先のメンバー ID、共通宛先は共通の印)、鍵の世代 (LADR-016) を入力に HKDF で導出し、セッションの開始で鍵とカウンターを同時に更新します。
- HKDF (RFC 5869、SHA-256) は cplat に足し、mock を足します (cplat の関数の mock は `app/cplat` の `mock_cplat`、OS の API の mock は testfw)。cplat の作業を porter の作業より前に行います。
- 証明書方式の `unicast_raw_group` では、固定のメンバーどうしはメンバー ID の小さい側が DTLS を始めます (範囲の端局は下記のとおり自分から始めます)。ハンドシェイクは相手ごとに 1 回です。
- 名簿のメンバーに、期待する証明書の名前を、省略できる項目として書けるようにします。書いたメンバーは名前が一致しない相手を拒否します (省略したメンバーの扱いは下記の `peer_names` の決定)。
- 証明書方式の `unicast_raw_group` の全員送信では、鍵が確立済みの相手にだけ送り、未確立の相手は相手ごとの結果に載せて、一部の失敗のコードを返します。
- 認証が終わる前の相手の仮の状態は、`max_peers` と同じ数の別の枠で持ちます。
- ノンスのカウンターは自局のセッションで 1 つにし、全宛先の系列で共有します (鍵は宛先ごとのまま)。上限に達したときの扱いは LADR-016 で定めます。
- 証明書方式の `unicast_raw_group` で、範囲の端局は ID の大小にかかわらず自分から固定のメンバーへ DTLS を始めます (範囲の端局どうしは通信相手になりません)。
- メンバー ID を持たない種別 (片方向の 7 種と移行の間の旧種別) は、ヘッダーのメンバー ID と、導出の入力の送信者と宛先の ID を 0 として、同じ導出を使います。
- 名簿の証明書の名前を省略したメンバーは、従来どおりサービスの `peer_names` で照合します (`ca_file` を指定したとき `peer_names` が必須、SAN の DNS 名または URI と照合する規則も従来どおり)。
- 受信側の再送攻撃の検出の窓は、固定長の 4,096 個 (相手ごとに 512 バイト) とします。窓の大きさは定数で、受け入れる到着の逆転の時間 (窓の大きさ ÷ 全体の送信の頻度) を `sizing.md` に書きます。
- 証明書方式の `unicast_group` は `unicast_raw_group` と同じ開始の規則とし、`tcp_group` は接続を始めた側が TLS を始めます。共通宛先の GROUP の鍵の配り方 (範囲の端局どうしが互いのアドレスを知らないため、相手ごとの DTLS では配れない) は、フェーズ 4 の案件で決めます (この案件で全 GROUP の方針を決めるとした決定との差)。
- 証明書方式では、ハンドシェイクを始める時点で、解放したセッションの記録の照合とセッションの新旧の検査を行い、外れたら仮の状態を作りません。完了の時点で、既存のピアのセッションの更新か新しいピアかを、証明書方式でない場合と同じ規則で決めます。鍵は、欠番と満杯による切断と、RAW の固定の相手の期限切れでは残し、それ以外の切断で捨てます (LADR-022)。
- 期限切れで解放した範囲の端局についても、(メンバー ID、セッション、受け取った最大のカウンター) を、受け入れを妨げない記録として残し、同じセッションのパケットはカウンターが記録より大きいものだけを受け入れます。記録の寿命は LADR-018 で定めます。
- 記録の枠が満杯で記録を捨てた後の古いパケットの再送は、残る危険として `security-review.md` と `config.md` に書きます。記録がある間は、期限の後も、最大の番号以下のパケットを受け入れません (LADR-018)。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 15:58 | [Q-030](261219-porter-service-reorganization-discussion.md#q-030-認証と暗号化の方針を決める時期) | A | なし | 方針を決める範囲 |
| 2026-12-19 15:58 | [Q-031](261219-porter-service-reorganization-discussion.md#q-031-同じ鍵でのノンスの重複の避け方) | A | なし | ノンスの重複の避け方 |
| 2026-12-19 15:58 | [Q-032](261219-porter-service-reorganization-discussion.md#q-032-証明書方式の-group-への対応時期) | A | なし | 証明書方式の対応時期 |
| 2026-12-19 19:33 | [Q-074](261219-porter-service-reorganization-discussion.md#q-074-事前共有鍵方式のセッション鍵の導出の入力) | A | なし | PSK のセッション鍵の導出の入力 |
| 2026-12-19 19:33 | [Q-075](261219-porter-service-reorganization-discussion.md#q-075-鍵の導出関数の提供先) | A | なし | HKDF を cplat に足す |
| 2026-12-19 19:33 | [Q-076](261219-porter-service-reorganization-discussion.md#q-076-raw-ユニキャスト-group-の-dtls-を始める側) | A | なし | DTLS を始める側 |
| 2026-12-19 19:33 | [Q-077](261219-porter-service-reorganization-discussion.md#q-077-証明書と名簿のメンバーの対応) | A | メンバー単位の証明書によるセキュリティ確保が過剰と判断できる場合は、従来とおりとできる解釈でよいか。(A は B に追加条件を持つと理解) | 証明書の名前の省略できる項目 |
| 2026-12-19 19:33 | [Q-078](261219-porter-service-reorganization-discussion.md#q-078-鍵が未確立の相手を含む全員送信) | A | なし | 鍵が未確立の相手を含む全員送信 |
| 2026-12-19 19:33 | [Q-079](261219-porter-service-reorganization-discussion.md#q-079-認証中の相手の状態の上限) | B | なし | 認証中の仮の状態の枠 |
| 2026-12-19 19:48 | [Q-082](261219-porter-service-reorganization-discussion.md#q-082-同じ-id-の複数の端局へ送る系列のノンス) | A | なし | カウンターをセッションで 1 つにする |
| 2026-12-19 20:48 | [Q-084](261219-porter-service-reorganization-discussion.md#q-084-範囲の端局との-dtls-を始める側) | A | なし | 範囲の端局が DTLS を始める |
| 2026-12-19 20:48 | [Q-087](261219-porter-service-reorganization-discussion.md#q-087-メンバー-id-を持たない種別の鍵の導出) | A | なし | ID を持たない種別の導出 |
| 2026-12-19 20:48 | [Q-089](261219-porter-service-reorganization-discussion.md#q-089-証明書の名前の項目と既存の-peer_names-の関係) | A | なし | peer_names との関係 |
| 2026-12-19 21:06 | [Q-093](261219-porter-service-reorganization-discussion.md#q-093-共有のノンスのカウンターと受信側の再送攻撃の検出の窓) | A | なし | 再送攻撃の検出の窓を 4,096 個にする |
| 2026-12-19 21:18 | 改訂した最終仕様の Fable による再検証 | なし | なし | 後の決定で置き換わった記載 (省略したメンバーを CA の検証だけで受け入れる、同じ ID ならセッションの小さい側が始める) を直し、mock の置き場所を cplat の慣例に合わせて明記 (記載の整合) |
| 2026-12-19 21:24 | [Q-101](261219-porter-service-reorganization-discussion.md#q-101-group-の証明書方式の方針を決める範囲) | A | なし | 証明書方式の方針の範囲 |
| 2026-12-19 22:20 | [Q-103](261219-porter-service-reorganization-discussion.md#q-103-証明書方式での記録とセッションの新旧の検査の時点) | A | なし | 証明書方式での記録の検査の時点と鍵の扱い |
| 2026-12-19 22:20 | [Q-107](261219-porter-service-reorganization-discussion.md#q-107-期限切れで解放した範囲の端局の古いパケットの再送) | A | なし | 期限切れの後の古いパケットの再送 |
| 2026-12-19 22:38 | [Q-111](261219-porter-service-reorganization-discussion.md#q-111-解放したセッションの記録の期限の後の再送) | A | なし | 記録の期限の後の再送は許容して文書に書く |

## LADR-011 設計前の確認と検証の方法

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

最終仕様を書く前に確かめる未確認点と、その確かめ方、各フェーズの検証の範囲、受入条件の出どころを決める必要がありました。

### 得られた事実

- アドバイザリの未確認点は U-01 から U-16 の 16 件です。
- porter の全体テストの所要時間は、まだ測っていません。

### 決定

- 最終仕様を書く前に、U-01、U-02 から U-05、U-08、U-09、U-13、U-14 を確かめます。ほかの未確認点は、該当するフェーズの作業で確かめます。
- U-02 から U-05 は、一時ディレクトリに置いた検証プログラムを WSL と Windows の両方で実行して確かめます。
- 局所のテストを WSL、Windows、CI で各フェーズに行い、porter の全体テストはフェーズ 1 の完了時と案件の最後に行います。
- 1 台の自動テストと、2 台の間の手動の確認を、完了の条件にします。手動の確認は、1 経路の場面を WSL と Windows の物理ホスト、2 経路の場面を cmk-lab1 と cmk-lab3 で行います (LADR-019)。
- 受入条件は、範囲に入る課題の受け入れ条件案を基にし、この検討の決定で読み替えて、最終仕様に一覧を書きます。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 15:58 | [Q-033](261219-porter-service-reorganization-discussion.md#q-033-設計の前に確かめる未確認点) | A、B、C、D、E | なし | 設計前に確かめる未確認点 |
| 2026-12-19 15:58 | [Q-034](261219-porter-service-reorganization-discussion.md#q-034-os-の動作を確かめる手段) | A | なし | OS の動作の確かめ方 |
| 2026-12-19 15:58 | [Q-037](261219-porter-service-reorganization-discussion.md#q-037-検証を行う環境と全体テストの時期) | A | なし | 検証の環境と全体テストの時期 |
| 2026-12-19 15:58 | [Q-038](261219-porter-service-reorganization-discussion.md#q-038-複数ホストの結合テストの範囲) | A | なし | 結合テストの範囲 |
| 2026-12-19 15:58 | [Q-039](261219-porter-service-reorganization-discussion.md#q-039-受け入れ条件の出どころ) | A | なし | 受入条件の出どころ |

## LADR-012 接続と受信の状態の資源の構成

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

再編成では、GROUP の参加者ごとの受信の状態 (通常の UDP の GROUP では送受信のウィンドウを含む) と、TCP GROUP の接続の扱いを、どの資源で持つかを決める必要がありました。範囲で書いたメンバーは、受け入れる端局の数が開く時点で分かりません。

### 得られた事実

- 現行の N:1 のサーバーは、ピアの登録のときにウィンドウを確保します ([Q-055](261219-porter-service-reorganization-discussion.md#q-055-受信の状態をオンデマンドで確保する対象) の Context)。
- 現行の TCP は、接続の公開、閉じる要求、回収を世代番号で管理します ([Q-028](261219-porter-service-reorganization-discussion.md#q-028-tcp-group-の受け付けの並行化) の Context)。
- `max_peers` は、同時に区別するピアの数の上限として現行にある設定の項目です ([Q-056](261219-porter-service-reorganization-discussion.md#q-056-範囲のメンバーから受け入れる端局の数の上限) の Context)。

### 決定

- TCP GROUP は、接続ごとにスレッドを持つ構造にし、現行の世代番号の仕組みを参加者ごとに持つ形で流用します。
- 送信者ごとの受信の状態は、固定のアドレスのメンバーを含むすべてのメンバーで、相手を認識したときに確保します (確保の方式は 1 つ)。
- サービスの `max_peers` を、固定の相手 (自局を除く) と範囲の端局を合わせた上限にします (LADR-017)。上限に達したら、新しい端局からの受信を破棄して通信記録に残します。
- ブロードキャストの GROUP は、経路ごとに受信用 (`INADDR_ANY` に bind) と送信用 (自局のアドレスに bind) の 2 つのソケットを持ち、受信した経路は送信元のアドレスで決めます。同じポートに 2 つのソケットを bind できることを、フェーズ 4 の実装の前に両 OS で確かめます。
- `tcp_group` では、範囲の端局が ID の大小にかかわらず自分から固定のメンバーへ接続し、固定のメンバーは範囲のメンバーへ接続を始めません。範囲の端局どうしは接続しません。
- GROUP を開くとき、自局のアドレスがない経路があれば、アドレスのある経路だけで開き、ない経路を診断出力に残します (LADR-026)。少なくとも 1 経路が必要です。
- open の引数で、経路ごとに bind するアドレスを省略可能な形で渡せるようにします。渡したアドレスは、その経路の範囲に含まれる必要があり、自局のインターフェイスにない場合は下記 (Q-110) のとおりです。省略した経路で、範囲に入る自局のアドレスが 2 つ以上あれば、open を失敗にします。
- open に渡した bind のアドレスが範囲の外なら `POTR_ERR_INVALID_ARGUMENT` です。範囲の中で open の時点で自局のインターフェイスにないアドレスは、自局のアドレスがない経路と同じに扱い、開いた後に実効 `health_interval` ごとに bind を再試行します (どの経路も開けなければ open は失敗します)。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 18:23 | [Q-028](261219-porter-service-reorganization-discussion.md#q-028-tcp-group-の受け付けの並行化) | A | なし | TCP GROUP の接続ごとのスレッド |
| 2026-12-19 18:23 | [Q-055](261219-porter-service-reorganization-discussion.md#q-055-受信の状態をオンデマンドで確保する対象) | A | なし | 受信の状態のオンデマンドの確保 |
| 2026-12-19 18:23 | [Q-056](261219-porter-service-reorganization-discussion.md#q-056-範囲のメンバーから受け入れる端局の数の上限) | A | なし | 受け入れる端局の数の上限 |
| 2026-12-19 19:06 | [Q-027](261219-porter-service-reorganization-discussion.md#q-027-ブロードキャスト-group-のソケット構成) | C | なし | U-04 の結果を見てから決める |
| 2026-12-19 19:06 | [Q-059](261219-porter-service-reorganization-discussion.md#q-059-ブロードキャスト-group-の経路ごとのソケットの構成) | A | なし | ブロードキャストの GROUP の経路ごとの 2 つのソケット |
| 2026-12-19 19:33 | [Q-080](261219-porter-service-reorganization-discussion.md#q-080-tcp-group-の範囲のメンバーとの接続) | A | TCP の GROUP における範囲の端局どうしは通信相手になり得ないという理解をした。これは仕様で問題ないと思う。 | TCP GROUP の範囲の端局との接続 |
| 2026-12-19 20:48 | [Q-090](261219-porter-service-reorganization-discussion.md#q-090-自局のアドレスがない経路を開く場合) | A | なし | アドレスのない経路 |
| 2026-12-19 22:20 | [Q-105](261219-porter-service-reorganization-discussion.md#q-105-範囲に入る自局のアドレスが-1-つの経路に-2-つ以上ある場合) | A | なし | bind するアドレスの明示 |
| 2026-12-19 22:38 | [Q-110](261219-porter-service-reorganization-discussion.md#q-110-渡した-bind-のアドレスが-open-の時点で自局にない場合) | A | なし | 自局にない bind のアドレスは後で再試行する |

## LADR-013 経路の選択

決定者: Tetsuo Honda  
最終更新日: 2026-12-19

### 背景と課題

GROUP では、相手ごとに使える経路が異なり得ます。現行の経路の優先グループは、サービスと各ピアの両方に選択の状態を持ち、N:1 はピアごとに評価します。GROUP で、何の単位で評価し、共通宛先でどの経路へ送り出すかを決める必要がありました。

### 得られた事実

- 経路の数、グループの番号、期限、切り戻しの時間はサービスで共通です。RAW は優先グループの指定を設定で拒否し、全経路へ送ります ([Q-072](261219-porter-service-reorganization-discussion.md#q-072-group-の経路の優先グループを評価する単位) の Context)。
- 受信側は、複数の経路から届いた同じパケットを捨てる重複排除を持ちます (`docs/protocol.md:149-152`)。

### 決定

- RAW でない GROUP の経路の優先グループは相手ごとに評価し、名簿でその相手に書いていない経路は、その相手の評価から除きます。
- 共通宛先の GROUP は、相手ごとの評価の和集合の経路へ送り出し、受信側は経路の間の重複を捨てます。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-19 19:33 | [Q-072](261219-porter-service-reorganization-discussion.md#q-072-group-の経路の優先グループを評価する単位) | A | ネットワークの通信の成立には、自端～ネットワーク機器～相手端のすべてが条件因子になる。したがって、相手毎に評価しないと、実際には接続できるのに接続状態にならない端が発生しうる。よって A。 | 経路の優先グループの相手ごとの評価 |
| 2026-12-19 19:33 | [Q-073](261219-porter-service-reorganization-discussion.md#q-073-共通宛先の-group-の送出経路の選び方) | A | Q-072 と同様に送達性を確保する。 | 共通宛先の GROUP の和集合の経路 |

## LADR-014 cplat に足す関数の形

決定者: Tetsuo Honda  
最終更新日: 2026-12-20

### 背景と課題

cplat に鍵導出 (HKDF) と自局のインターフェイスのアドレスの列挙を足すことは決まっていましたが (LADR-010、LADR-005)、公開する関数の名前、引数、分け方は決めていませんでした。cplat の実装 (WBS 4.1.1) の前に決める必要がありました。

### 得られた事実

- cplat の暗号の関数は `cplat/crypto/crypto.h` にあり、出力を先頭の引数に置き、成功で `CPLAT_OK`、失敗で負のコードを返します。鍵の導出の関数 `cplat_passphrase_to_key` も同じヘッダーにあります ([Q-112](261219-porter-service-reorganization-discussion.md#q-112-cplat-の鍵導出-hkdf-の関数の形) の Context)。
- RFC 5869 の HKDF (SHA-256) の出力の長さの上限は 8,160 バイトで、salt は省略できます ([Q-112](261219-porter-service-reorganization-discussion.md#q-112-cplat-の鍵導出-hkdf-の関数の形) の Context)。
- porter が列挙に求めるのは、名簿の固定アドレスとの一致と範囲の判定に使う IPv4 アドレスだけで、porter のテストはループバックのアドレスを使います ([Q-113](261219-porter-service-reorganization-discussion.md#q-113-cplat-の自局のインターフェイスのアドレスの列挙の関数の形) の Context)。

### 決定

- `cplat/crypto/crypto.h` に、抽出と展開を 1 回で行う `cplat_hkdf_sha256(key_out, key_size, input_key, input_key_size, salt, salt_size, info, info_size)` を 1 つ足します。出力の長さが 0 または 8,160 バイトを超える場合と、必須のポインターが NULL の場合は `CPLAT_ERR_INVALID_ARGUMENT` を返します。salt は NULL と 0 で省略できます。
- 自局のインターフェイスの列挙は、稼働中のインターフェイスの IPv4 アドレス (ループバックを含む、ネットワーク バイト オーダー) を利用側の配列に書き、全件数を返す関数 1 つとします。容量が足りない場合は書ける分だけ書いて `CPLAT_ERR_BUFFER_TOO_SMALL` を返し、配列を NULL、容量を 0 にした件数だけの問い合わせを受け付けます。ライブラリはメモリを確保しません。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-20 07:47 | [Q-112](261219-porter-service-reorganization-discussion.md#q-112-cplat-の鍵導出-hkdf-の関数の形) | A | なし | 抽出と展開を 1 回で行う関数 1 つ |
| 2026-12-20 07:47 | [Q-113](261219-porter-service-reorganization-discussion.md#q-113-cplat-の自局のインターフェイスのアドレスの列挙の関数の形) | A | なし | 利用側の配列に書き、全件数を返す関数 1 つ |

## LADR-015 フェーズ 2 の公開の名前と鍵導出の形式

決定者: Tetsuo Honda  
最終更新日: 2026-12-20

### 背景と課題

フェーズ 2 の実装で、最終仕様が定めていない公開の型とメンバーの名前、HKDF の info の形式、GROUP 以外の種別での検索の API の戻り値が必要になりました。

### 得られた事実

- 最終仕様は、構造体の直接指定で `potr_service_def` に共通のポート、名簿の配列 (メンバー ID、経路ごとのアドレスまたは範囲、証明書名) と件数を持たせることを定めています ([Q-114](261219-porter-service-reorganization-discussion.md#q-114-フェーズ-2-で追加する公開の型とメンバーの名前) の Context)。
- 最終仕様は、導出に含める情報 (プロトコル版、サービス ID、送信者のメンバー ID とセッション、宛先を表す値) を定め、直列化の形式は定めていません ([Q-115](261219-porter-service-reorganization-discussion.md#q-115-事前共有鍵からセッション鍵を導出する入力のバイト列) の Context)。
- 最終仕様は、種別が対応しない操作に `POTR_ERR_UNSUPPORTED` を使います ([Q-116](261219-porter-service-reorganization-discussion.md#q-116-group-以外の種別で検索の-api-を呼んだときの戻り値) の Context)。

### 決定

- 公開の名前: `potr_member_def` (`member_id`、`addr[POTR_MAX_PATH]`、`cert_name`)、`potr_service_def` の `port`、`members`、`member_count`、`potr_peer_path_addr` (`path_index`、`address`)、`potr_peer_info` (`member_id`、`path_count`、`paths`)、`potr_service_open` と `potr_service_open_from_config` の `role` の直後の `member_id`、`bind_addrs`、`bind_addr_count` とします。
- HKDF の info は、ラベル `"porter-psk-session-v6"` (21 バイト、終端 NUL を含まない)、プロトコル版 (4)、サービス ID (8)、送信者のメンバー ID (4)、セッションの開始時刻の秒 (8)、ナノ秒 (8)、セッションの識別子 (4)、宛先の種別 (1、1 は個別、2 は共通宛先)、宛先のメンバー ID (4、共通宛先では 0)、鍵の世代 (16、LADR-016) の順の固定長 78 バイトとし、整数はネットワーク バイト オーダーとします。`docs/protocol.md` に記載します。
- GROUP 以外の種別では、`potr_peer_find_by_member`、`potr_peer_find_by_address`、`potr_peer_get_info` は引数とハンドルの検証の後に `POTR_ERR_UNSUPPORTED` を返します。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-20 22:22 | [Q-114](261219-porter-service-reorganization-discussion.md#q-114-フェーズ-2-で追加する公開の型とメンバーの名前) | A | なし | 実装した名前で確定 |
| 2026-12-20 22:22 | [Q-115](261219-porter-service-reorganization-discussion.md#q-115-事前共有鍵からセッション鍵を導出する入力のバイト列) | A | なし | 実装した形式で確定し、protocol.md に記載 |
| 2026-12-20 22:22 | [Q-116](261219-porter-service-reorganization-discussion.md#q-116-group-以外の種別で検索の-api-を呼んだときの戻り値) | A | なし | GROUP 以外では POTR_ERR_UNSUPPORTED |

## LADR-016 送信のカウンターの上限での鍵の世代の更新

決定者: Tetsuo Honda  
最終更新日: 2026-12-20

### 背景と課題

最終仕様は、送信のカウンターが上限に達したら送信を止めて新しいセッションを始めると定めていました。現行の挙動 (送信を止めて `POTR_ERR_DISCONNECTED` を返し、利用側の開き直しで新しいセッションを始める) を保つか、porter の中で自動で更新するかが一意に決まっていませんでした。

### 得られた事実

- 現行は、カウンター (8 バイト) が上限に達すると送信を止めて `POTR_ERR_DISCONNECTED` を返し、N 対 1 のサーバーではその相手を切断します ([Q-117](261219-porter-service-reorganization-discussion.md#q-117-送信のカウンターが上限に達したときの新しいセッション) の Context)。
- 1 秒に 100 万パケットを送り続けても、上限に達するまで約 58 万年かかります ([Q-117](261219-porter-service-reorganization-discussion.md#q-117-送信のカウンターが上限に達したときの新しいセッション) の Context)。
- 自動で更新するには、排他、送信中のデータ、新しいセッションの値の大小、相手への通知、TCP、証明書方式の扱いを決める必要があります ([Q-117](261219-porter-service-reorganization-discussion.md#q-117-送信のカウンターが上限に達したときの新しいセッション) の Context)。

- AES-GCM の公表された使用量の余裕は、RFC 9001 の 6.6 節で 2^23 パケット、RFC 8446 の 5.5 節で 2^24.5 個のレコードです。現行は同じ鍵を 2^64 まで使います ([Q-118](261219-porter-service-reorganization-discussion.md#q-118-送信のカウンターの上限で鍵を替える方式) の Context)。
### 決定

- カウンターの上限への到達は利用側に見せません。セッションの識別 (開始時刻と識別子) を保ち、同じセッションの中で鍵の世代を進めます。`peer_id`、受信の窓、並べ替え、断片の結合、NACK の記録、再送攻撃の検出の窓、通番、TCP の接続を保ち、切断と接続の通知、FIN、受信の状態の作り直しを起こしません。
- 送出番号は、内部では 1 つの単調な 128 ビットの整数 (完全な番号) とし、0 に戻しません。ヘッダーには下位 96 ビットを載せます。ヘッダーは 92 バイトから 96 バイトになります。送出番号はオフセット 44 から連続した 12 バイト (上位 4 バイトが 44、下位 8 バイトが 48) に置き、`member_id` をオフセット 40、`session_tv_nsec` をオフセット 88 へ移して、8 バイトのフィールドをすべて 8 の倍数の位置にします。パディングは設けません。世代は「送出番号 >> 23」で求めます。ノンスは `session_id` と送出番号の下位 8 バイトです。受信の窓と期限切れの記録は、ヘッダーの値から復元した完全な番号の大小で比べます。
- 世代は 2^23 パケットごとに進めます (固定のプロトコル定数)。
- 世代ごとの鍵は、元の秘密 (事前共有鍵、証明書方式で取り出した向きごとの秘密、配ったグループ鍵) から、世代を入力に含めて HKDF で直接導出します。世代は info の末尾に 16 バイト (128 ビット、ネットワーク バイト順) で加え、事前共有鍵の info は 78 バイトにします。証明書方式とグループ鍵も同じ形の info にし、ラベル (`porter-cert-session-v6`、`porter-group-session-v6`) だけを替えます。
- 送出番号が 2^96 に達しても切断しません。番号の一巡の回数をワイヤーに載せずに鍵の導出の入力に含め、受信側は、受け取った最大の番号に最も近い値として完全な番号を復元します。受信の窓と期限切れの記録は、完全な番号で比べます。一巡の後に初めて受信する局が照合できないことは、帰結として許容し、文書に書きます。完全な番号が 2^128 に達した場合は、折り返さずに送信を止めて切断します (物理的に到達しえないため、切断しない方針との形式上の衝突を許容します)。
- 認証に失敗したパケットの数を、認証タグの照合に失敗した回数だけ数えます。単位は照合に使った元の秘密ごと (事前共有鍵とグループ鍵は受信局のサービスに 1 つ、証明書方式は相手ごとの受信の秘密に 1 つ) で、元の秘密が替わるときだけ 0 に戻します。
- 基準は 2^52 です。基準の 2^-16 から、数が 2 倍になるたびに警告を記録し、基準に達したことをエラーとして記録します。元の秘密は替えません。
- 基準に達したら、その秘密での受信を止め、その秘密を使う相手を切断して通知します。この扱いは、カウンターの上限への到達を見せない方針の対象外です。事前共有鍵とグループ鍵では送信も止め、送信の API は `POTR_ERR_DISCONNECTED` を返します。
- 同じ秘密を複数の受信局が持つ場合は、基準を、設定から求めた最大の局の数 (2 のべきに切り上げ) で割ります。GROUP 以外の種別では、1 対 1 の種別を 2 局、`unicast_bidir_n1` を `max_peers` + 1 局とし、受信局の数が設定にない種別 (片方向のマルチキャスト、ブロードキャスト) は補正しません。補正後の基準が 2^36 を下回る設定は、設定エラーにします。

### 経緯

| 日時 (JST) | 源泉 | ユーザーの選択 | ユーザーのコメント | 決定への反映 |
| --- | --- | --- | --- | --- |
| 2026-12-20 22:38 | [Q-117](261219-porter-service-reorganization-discussion.md#q-117-送信のカウンターが上限に達したときの新しいセッション) | B | 現実問題起きないとしても、ユーザーに切断を見せることは、許容すべきではないように思う。透過的にセッションを継続できるべき | porter の中で透過的に新しいセッションへ移る |
| 2026-12-20 23:09 | [Q-118](261219-porter-service-reorganization-discussion.md#q-118-送信のカウンターの上限で鍵を替える方式) | A | なし | セッションを保ち、鍵だけを世代で替える (新しいセッションへ移る決定を改めた) |
| 2026-12-20 23:09 | [Q-119](261219-porter-service-reorganization-discussion.md#q-119-送出番号と鍵の世代のワイヤーの形) | A | なし | 96 ビットの単調な送出番号、ヘッダー 96 バイト |
| 2026-12-20 23:09 | [Q-120](261219-porter-service-reorganization-discussion.md#q-120-鍵の世代を進める間隔) | A | なし | 2^23 パケットごとに世代を進める |
| 2026-12-20 23:09 | [Q-121](261219-porter-service-reorganization-discussion.md#q-121-世代ごとの鍵の作り方) | A | なし | 元の秘密から世代ごとに直接導出する |
| 2026-12-20 23:09 | [Q-122](261219-porter-service-reorganization-discussion.md#q-122-送出番号の最終の上限に達したときの扱い) | A | なし | 2^96 で送信を止める |
| 2026-12-20 23:09 | [Q-123](261219-porter-service-reorganization-discussion.md#q-123-認証に失敗したパケットの数の上限の扱い) | A | なし | 認証の失敗の数の上限をこの案件で扱う |
| 2026-12-20 23:33 | 対話 | — | 2^96 でも切断したくない | Q-122 の「送信を止める」を改め、2^96 でも切断しないとした。方式は Q-124 で確認する |
| 2026-12-20 23:41 | [Q-124](261219-porter-service-reorganization-discussion.md#q-124-送出番号の最終の上限での継続の方式) | A | なし | 一巡の回数を復元し、2^96 でも切断しない |
| 2026-12-20 23:41 | [Q-125](261219-porter-service-reorganization-discussion.md#q-125-認証の失敗として数える事象) | A | なし | 照合の失敗だけを数える |
| 2026-12-20 23:41 | [Q-126](261219-porter-service-reorganization-discussion.md#q-126-認証の失敗を数える単位) | A | なし | 元の秘密ごとに数える |
| 2026-12-20 23:41 | [Q-127](261219-porter-service-reorganization-discussion.md#q-127-鍵の世代が進んだときの失敗の数) | A | なし | 元の秘密が替わるときだけ 0 に戻す |
| 2026-12-20 23:41 | [Q-128](261219-porter-service-reorganization-discussion.md#q-128-認証の失敗の数の基準の値) | A | なし | 基準は 2^52 |
| 2026-12-20 23:41 | [Q-129](261219-porter-service-reorganization-discussion.md#q-129-同じ秘密を複数の受信局が持つ場合の基準の補正) | B | なし | 前提の変化により未解決。Q-133 で確認 |
| 2026-12-20 23:41 | [Q-130](261219-porter-service-reorganization-discussion.md#q-130-認証の失敗の数の警告) | A | なし | 2^-16 から 2 倍ごとに警告 |
| 2026-12-20 23:41 | [Q-131](261219-porter-service-reorganization-discussion.md#q-131-認証の失敗の数による元の秘密の更新) | A | なし | 元の秘密を替えない |
| 2026-12-20 23:41 | [Q-132](261219-porter-service-reorganization-discussion.md#q-132-認証の失敗の数が基準を超えたときの処置) | B | 攻撃を受けている場合は、切断を許容して安全であるべきと判断した | 基準で受信を止めて切断する |
| 2026-12-20 23:43 | [Q-133](261219-porter-service-reorganization-discussion.md#q-133-受信を止める場合の局の数による補正) (対話) | A | なし | 受信を止める場合も局の数による補正を保つ。Q-129 の B を確定 |
| 2026-12-21 06:45 | [Q-134](261219-porter-service-reorganization-discussion.md#q-134-送出番号の上位-4-バイトの位置) (対話) | B | パディングを入れ後続メンバーが境界に合うようにしたら良いのでは | 連続した 12 バイトと境界の両立。具体的な配置は Q-142 で確認 |
| 2026-12-21 06:45 | [Q-135](261219-porter-service-reorganization-discussion.md#q-135-事前共有鍵の導出の入力での世代の位置と幅) (対話) | A | なし | info の末尾に世代を 16 バイト |
| 2026-12-21 06:45 | [Q-136](261219-porter-service-reorganization-discussion.md#q-136-証明書方式とグループ鍵での世代の鍵の導出の入力) (対話) | A | なし | 事前共有鍵と同じ形の info でラベルだけ替える |
| 2026-12-21 06:45 | [Q-137](261219-porter-service-reorganization-discussion.md#q-137-group-以外の種別での局の数) (対話) | A | なし | 種別ごとに局の数を求め、分からない種別は補正しない |
| 2026-12-21 06:45 | [Q-138](261219-porter-service-reorganization-discussion.md#q-138-広い-cidr-の範囲で下がる基準の扱い) (対話) | B | なし | 補正後の基準が 2^36 を下回る設定は設定エラー |
| 2026-12-21 06:45 | [Q-139](261219-porter-service-reorganization-discussion.md#q-139-事前共有鍵とグループ鍵で基準に達した後の送信) (対話) | A | なし | 送信も止め POTR_ERR_DISCONNECTED を返す |
| 2026-12-21 06:45 | [Q-140](261219-porter-service-reorganization-discussion.md#q-140-完全な番号の-128-ビットの上限) (対話) | A | なし | 2^128 で送信を止めて切断する |
| 2026-12-21 06:45 | [Q-141](261219-porter-service-reorganization-discussion.md#q-141-一巡した後に初めて受信する局) (対話) | A | なし | 帰結として許容し文書に書く |
| 2026-12-21 06:45 | [Q-142](261219-porter-service-reorganization-discussion.md#q-142-連続した送出番号と境界を両立するヘッダーの配置) (対話) | A | なし | member_id を 40、session_tv_nsec を 88 へ移し 96 バイトを保つ。Q-134 を解決 |

## LADR-017 max_peers の検査の数え方

### 背景と課題

`max_peers` は相手の数の上限で、固定の相手だけで上限を超える設定は拒否します。フェーズ 3 の実装は自局も数え、正しい設定を拒否していました。設定ファイルだけの検証では、どの局で使うかが分かりません。

### 得られた事実

- 固定の局から見た固定の相手の数は「固定のメンバーの数 - 1」、範囲の端局から見た数は「固定のメンバーの数」です。

### 決定

- サービスを開くときは、自局を除いた固定の相手の数を `max_peers` と比べます。
- 自局が分からない設定ファイルの検証では、範囲のメンバーがあれば固定のメンバーの数、なければ固定のメンバーの数 - 1 を `max_peers` と比べます。

### 経緯

- 2026-12-22 07:20: [Q-144](261219-porter-service-reorganization-discussion.md#q-144-自局が分からない設定ファイルの検証での-max_peers-の数え方) で、ユーザーが検討用 Markdown に A (推奨) を記入しました。補足はありません。

## LADR-018 GROUP の個別切断の意味

### 背景と課題

GROUP の個別切断 (`potr_peer_disconnect()`) は、相手が動き続ける限り、再起動するまで再び接続しない設計でした。フェーズ 3 の実装の照合で、証明書方式だけが約 10 秒後に戻ることが分かり、扱いを決める必要がありました。

### 得られた事実

- 既存の `unicast_bidir_n1` の個別切断は、相手の情報を解放し、相手の次の PING で再び接続します。接続を拒み続ける操作 (閉塞) はありません。
- 「新しいセッションで来るまで戻らない」動作は、Q-095、Q-099、Q-100、Q-104 の回答で加わりました。これらの質問では、既存の動作との違いを示していませんでした。

### 決定

- `unicast_raw_group` では、個別切断を使えません (`POTR_ERR_UNSUPPORTED`)。送りっぱなしの種別で、接続の概念がなく、切断の概念もないためです。
- `unicast_group` と `tcp_group` では、個別切断は相手との接続をいったん切る操作です。監視の期限の後は、認証の方式によらず、同じセッションの相手と再び接続します。記録がある間は、その相手へ何も送りません。接続していない相手を個別切断した場合は、`POTR_ERR_DISCONNECTED` を返し、状態を変えません。実装は、それぞれのフェーズで行います。
- 切断した相手から受け取った最大の完全な番号は、時間では忘れず、それより大きい番号のパケットだけを受け入れます。範囲の端局の記録は、枠が足りなくなったときに古い順に捨てます。FIN と監視の期限切れの両方に当てはめます。
- 相手からの接続を拒み続ける「閉塞」と「閉塞解除」は、今回は作らず、追加すべき要件として残課題一覧の BL-006 に記録します。

### 経緯

- 2026-12-19: Q-099 などで、個別切断の記録だけ期限を延ばすことを選びました。
- 2026-12-22 07:27: [Q-143](261219-porter-service-reorganization-discussion.md#q-143-個別切断した固定の相手と記録の期限の後に再び接続するか) で、既存の種別は切断の後も要求があれば再び接続する動作で一貫しているはず、という指摘がありました。
- 2026-12-22 07:27: [Q-145](261219-porter-service-reorganization-discussion.md#q-145-group-の個別切断の後に再び接続するか) で、ユーザーが検討用 Markdown に A (推奨) を記入しました。補足は、「閉塞」と「閉塞解除」を追加すべき要件として残課題一覧に書き足すことでした。
- 2026-12-22 19:33: [Q-146](261219-porter-service-reorganization-discussion.md#q-146-まだ一度も受信していない固定の相手を個別切断したときの戻り値) と [Q-147](261219-porter-service-reorganization-discussion.md#q-147-切断の記録の期限の後に古い-data-を再送される危険を防ぐか) で、ユーザーが検討用 Markdown に A (推奨) を記入しました。補足はありません。接続していない相手の戻り値と、記録の期限の後の再送の防止を加えました。
- 2026-12-22 20:26: [Q-158](261219-porter-service-reorganization-discussion.md#q-158-unicast_raw_group-の個別切断を残すか) で、ユーザーが A (`unicast_raw_group` では使えないようにする) を記入しました。補足は「そもそも unicast_raw では、接続の概念がないので、切断の概念もない。」です。[Q-159](261219-porter-service-reorganization-discussion.md#q-159-切断の記録を時間で忘れるか) は A (時間では忘れない) で、補足はありません。Q-147 の「もう 1 期限だけ残す」を改めました。

## LADR-019 AC-21 の 2 台間の確認の構成

### 背景と課題

受入条件 AC-21 は、2 台間の手動確認を求めています。WSL と Windows の物理ホストの間にはサブネットが 1 つしかなく、2 経路の場面を実行できません。

### 得られた事実

- cmk-lab1 (Linux) と cmk-lab3 (Windows) の間には 2 つのサブネットがあり、2 経路を含む 16 場面を実行できます。

### 決定

- 1 経路の場面は WSL と Windows の物理ホスト、2 経路の場面は cmk-lab1 と cmk-lab3 の結果で判定します。

### 経緯

- 2026-12-22 19:33: [Q-148](261219-porter-service-reorganization-discussion.md#q-148-ac-21-の-2-台間の確認で2-経路の場面をどの構成で判定するか) で、ユーザーが検討用 Markdown に A (推奨) を記入しました。補足はありません。

## LADR-020 分割したメッセージの続きの印

### 背景と課題

再送を行わない種別で、分割したメッセージの先頭が届かないと、残った末尾が正しいデータとして利用側に通知されます。機能仕様の `POTR-MESSAGE-FUNC-006` に反します。

### 得られた事実

- 要素のフラグには「続きがある」印だけがあり、最後の断片と、分割していないメッセージを区別できません。
- プロトコルの版 6 は、まだ公開していません。

### 決定

- 2 つ目以降の断片に、前の断片の続きであることを示す印を、要素のフラグに加えます。プロトコルの版は 6 のままです。
- 受信側は、先頭を受け取っていない状態で続きの印のある断片を受け取ったら、そのメッセージの終わりまで捨てます。
- すべての種別に当てはめます。再送を行う種別でも、送信の途中から受信者が加わった場合や、再送できずに受信を再開した場合に、末尾だけが残るためです。

### 経緯

- 2026-12-22 19:33: [Q-149](261219-porter-service-reorganization-discussion.md#q-149-分割したメッセージの末尾だけが届いたことを見分ける方法) で、ユーザーが検討用 Markdown に A (推奨) を記入しました。補足はありません。
- 2026-12-22 20:14: 最終仕様のレビューで、再送を行う種別でも途中からの受信で同じことが起こると分かり、対象を全種別に広げました。

## LADR-021 送るパケットの大きさの決め方

### 背景と課題

既定の `max_payload` 1,400 では、パケットが 1,524 バイトになり、一般的な Ethernet の MTU 1,500 を超えて IP の断片になります。断片の追い越しにより、再送を行わない種別で連続したデータがほとんど届きませんでした。

### 得られた事実

- 自局の NIC の MTU は、Linux と Windows のどちらでも取得できます。相手の MTU と受信バッファーの大きさは、相手に知らせてもらわないと分かりません。
- `unicast_raw`、`multicast_raw`、`broadcast_raw` は、受信側から送信側へ届くパケットがありません。
- ヘッダーの `time_state` 32 ビットのうち、使っているのは 2 ビットだけです。

### 決定

- 規則は全種別で同じです。送る大きさは、`max_payload` と自局の全経路の MTU の最小値で決まる「自局の上限」です。相手のより小さい値を観測したら、次の送信から縮めます。`max_payload` を超えて広げることはなく、相手の値を知るために送信を待たせません。
- `max_payload` の既定値は 1,376 バイトです。MTU に収まらない値を明示した場合も、MTU に収まるように縮めます。
- 各局は、自局の上限を全パケットのヘッダーに載せて相手に知らせます。片方向の RAW の 3 種は、受信側から届くパケットがないため、自局の上限だけで決まります。
- TCP の自局の上限は、MTU によらず `max_payload` だけで決めます。両端の値が違う場合は、小さいほうに合わせます。
- 相手に合わせた分割は、送信スレッドが送る直前に行います。分けて出た余りは、同じメッセージの続きと同じパケットに詰めます。相手のいまの値より大きいパケットの再送を求められたら、再送せずに REJECT を返します。鍵の確立のパケットは、常に 1,376 バイト以下で送ります。
- `unicast`、`multicast`、`broadcast` でも、DATA の送信中に `health_interval` ごとの PING を出します。片方向の RAW の 3 種は、これまでどおり、送信中は出しません。
- `unicast`、`multicast`、`broadcast` では、監視の期限の内にある受信者の最小値を使い、小さい受信者がいなくなったら、自局の上限を超えない範囲で元に戻します。
- 証明書方式の UDP で、鍵の確立に足りない `max_payload` (256 バイト未満) は設定エラーにします。
- 受信側は、`max_message_size` を超えるメッセージを、1 パケットで届いた場合も捨てて、診断出力に残します。`max_message_size` が受信側の上限でもあることと、推奨する最小値が 1,376 バイトであることを文書に書きます。

### 経緯

- 2026-12-22 19:29: [Q-150](261219-porter-service-reorganization-discussion.md#q-150-既定の最大ペイロード長を-mtu-に収まる値にするか) で、ユーザーが A (既定値を 1,376 にする) を記入し、対話で、OS から取得した全経路の MTU の最小値を採る案を示しました。
- 2026-12-22 19:43: [Q-151](261219-porter-service-reorganization-discussion.md#q-151-送るパケットの大きさを-os-の-mtu-に合わせて決めるか) で、ユーザーが D を記入しました。両端の MTU の最小値を小さなパケットで交換し、両端の最小値に合わせ、省略したときは大きくもする、という補足です。[Q-152](261219-porter-service-reorganization-discussion.md#q-152-mtu-より大きい-max_payload-を明示した場合の扱い) は A です。
- 2026-12-22 19:57: [Q-153](261219-porter-service-reorganization-discussion.md#q-153-受け取れる大きさを相手へ知らせる場所)、[Q-154](261219-porter-service-reorganization-discussion.md#q-154-data-の送信中にも-ping-を出すか)、[Q-155](261219-porter-service-reorganization-discussion.md#q-155-相手の値が分からない構成で大きい-max_payload-を使うか)、[Q-156](261219-porter-service-reorganization-discussion.md#q-156-max_payload-を省略したときに自動で広げる上限) で、ユーザーが A (推奨) を記入しました。補足はありません。
- 2026-12-22 20:14: 最終仕様のレビューの指摘により、大きさが小さくなったときの再送、TCP、鍵の確立のパケット、`health_interval` を無効にした構成の扱いを加えました。途中の機器だけ MTU が小さい場合は、Q-151 で示した限界のとおり、利用者が `max_payload` を小さくします。
- 2026-12-22 20:26: [Q-160](261219-porter-service-reorganization-discussion.md#q-160-raw-の-group-で送る大きさを決める材料) で、ユーザーが A (推奨) を記入しました。補足は「双方向の場合は max_payload より広げることもあると回答したが、常に小さくする方向としたほうがいいので、全種別で max_payload を超える値に拡大することはやめたい。」です。Q-151 の「省略したときは大きくもする」と、Q-156 の 8,876 バイトまでの自動の拡大を取りやめ、全種別を 1 つの規則にしました。
- 2026-12-23 03:21: [Q-162](261219-porter-service-reorganization-discussion.md#q-162-小さい受信者が去った後に送る大きさを戻すか) と [Q-163](261219-porter-service-reorganization-discussion.md#q-163-証明書方式で鍵を確立できない小さい-max_payload-の扱い) で、ユーザーが対話で A (推奨) を選びました。補足はありません。
- 2026-12-23 03:32: [Q-161](261219-porter-service-reorganization-discussion.md#q-161-片方向の-raw-でも送信中に-ping-を出すか) で、ユーザーが対話で B (推奨) を選びました。補足の、追い越しへの待ち合わせは、[Q-164](261219-porter-service-reorganization-discussion.md#q-164-raw-の追い越しへの待ち合わせを既定で有効にするか) と [Q-165](261219-porter-service-reorganization-discussion.md#q-165-待っても欠番が届かないときに待たせていたデータを渡すか) で確かめます。
- 2026-12-23 18:20: 受信側が 1,376 バイトまで受け取れるようになることで、`max_message_size` を超える 1 パケットのメッセージの扱いが必要になりました。[Q-169](261219-porter-service-reorganization-discussion.md#q-169-max_message_size-を超える-1-パケットのメッセージを受け取ったときの扱い) で、ユーザーが A (推奨) を選びました。補足は「推奨する最小値は 1,376 であることを併記するとよいだろう。」です。
- 2026-12-23 20:22: 相手に合わせて分け直したときの、余りの扱いの定めがありませんでした。[Q-170](261219-porter-service-reorganization-discussion.md#q-170-相手に合わせて縮めたときの余りの詰め方) で、ユーザーが対話で A (推奨) を選びました。補足はありません。

## LADR-022 RAW の GROUP の位置付けと送信の条件

### 背景と課題

大きさの交換 (LADR-021) の導入にあたり、`unicast_raw_group` で、相手の受け取れる大きさが分かる前に送るかどうかを決める必要がありました。

### 得られた事実

- 既存の双方向の種別 (`unicast_bidir`、`unicast_bidir_n1`) は、相互の PING で接続してから送ります。大きさの交換は、最初の DATA の前に済みます。
- `unicast_raw_group` は、固定の相手には接続の前でも送ります (Q-058)。

### 決定

- RAW の GROUP の 3 種 (`unicast_raw_group`、`multicast_raw_group`、`broadcast_raw_group`) は、片方向の RAW の送りっぱなしを保ったまま、受信ポートを共用するためのものです。双方向として扱いません。送信は、相手の起動、受信、接続、大きさの交換を待ちません。
- `unicast_raw_group` の固定の相手には、起動、受信、接続の有無によらず送ります。固定の相手の期限切れの後も送り続け、未送信のデータも捨てません (Q-058、Q-106)。証明書方式でも同じで、鍵を残して送り続け、鍵の確立のやり直しが済んだ時点で新しい鍵に替えます。
- 送る大きさは LADR-021 の規則で決め、相手のより小さい値を観測したら縮めます。

### 経緯

- 2026-12-22 19:57: ユーザーが対話で「双方向の場合は、なにかしらの交換で双方の MTU がわかるまでは通信を開始しないことになるはず。」と指示しました。エージェントがこれを `unicast_raw_group` にも当てはめ、[Q-058](261219-porter-service-reorganization-discussion.md#q-058-まだ受信していない端局と範囲への全員送信) と [Q-106](261219-porter-service-reorganization-discussion.md#q-106-未送信のデータを捨てる切断の範囲) の動作を改めました。
- 2026-12-22 20:07: ユーザーが対話で「unicast_raw_group は双方向として扱わない。RAW の送りっぱなしを保ち、LADR-022 の変更を取り消して Q-058 と Q-106 の動作に戻すこと。相手の大きさは、分かった時点から合わせる。」と指示しました。19:57 の変更を取り消しました。
- 2026-12-22 20:09: ユーザーが対話で「RAW の GROUP の 3 種 (unicast_raw_group、multicast_raw_group、broadcast_raw_group) は、片方向の RAW の送りっぱなしを保ったまま、受信ポートを共用するためのもので、双方向として扱わない。」「GROUP の定義もこれに合わせて直すこと。相手の大きさは、分かった時点から合わせ、送信は待たせない。」と指示しました。対象を 3 種に広げ、最終仕様の GROUP の定義を改めました。
- 2026-12-22 20:26: [Q-157](261219-porter-service-reorganization-discussion.md#q-157-証明書方式の-raw-の-group-で期限切れの後も送り続けるか) で、ユーザーが A (推奨) を記入しました。補足はありません。証明書方式の期限切れの例外 (Q-103、Q-108) をなくしました。

## LADR-023 GROUP の本質と 14 種別の性格

### 背景と課題

最終仕様の GROUP の説明が、RAW の系統と RAW でない系統で食い違い、送受信のポートの削減が全 GROUP の共通の目的であることと、元の種別の性格を変えないことが読み取れませんでした。

### 得られた事実

- 片方向の `unicast` は、相手を待たずに送ります。`unicast_group` は、接続済みの相手だけに送る仕様でした (Q-081)。ほかの 6 組は、送り始める条件と再送の有無がそろっていました。

### 決定

- GROUP は、片方向の種別の性格 (RAW かどうか、送り始める条件、再送の有無) を変えずに、参加者が送受信のポートを 1 つに共用する構成です。
- `unicast_group` は、`unicast` と同じく相手を待たずに送ります。固定の相手には接続の有無によらず送り、範囲の端局には認識した後に送ります。固定の相手の監視の期限切れでは、未送信のデータを捨てません。
- 14 種別の目的と性格を、最終仕様と機能仕様に 1 つの表で示します。機能仕様には、公開している種別だけを記載します。
- `unicast_group` で個別切断をどう扱うか ([LADR-018](#ladr-018-group-の個別切断の意味)) は、相手を待たずに送る動作に合うかを、フェーズ 5a の案件で確かめ直します。

### 経緯

- 2026-12-19 19:48: [Q-081](261219-porter-service-reorganization-discussion.md#q-081-raw-でないユニキャスト-group-の全員送信の対象) で A (接続済みの相手だけに送る) を選びました。
- 2026-12-22: ユーザーが対話で「GROUP は、本質的にはポートの共用を行うものであり、RAW の性格と RAW なしの性格は維持しつつ送受信ポートの削減を実現できることが明確か。」と確認しました。
- 2026-12-22 20:37: 定義と表の案に対し、ユーザーが対話で「定義と表の案を、最終仕様と機能仕様に反映してよい。食い違いは設計不良で、相手を待たずに送るべき。」と指示しました。Q-081 の回答を改めました。

## LADR-024 RAW の追い越しへの待ち合わせ

### 背景と課題

RAW の種別は、既定ではパケットが 1 つ追い越されただけで切断を通知し、遅れて届いたパケットを捨てていました。送る大きさの調整 (LADR-021) で IP の断片による追い越しは減りますが、2 経路の複製の遅れなどは残ります。

### 得られた事実

- 既存の `reorder_timeout` は全種別で使えますが、既定は 0 (待たない) です。
- 待っても欠番が届かないと、待つ間に届いた後続のデータもすべて捨てていました。
- DATA、切断、接続の通知は、1 つの待ち行列に登録した順に、1 本の通知スレッドが利用側へ渡します。

### 決定

- `reorder_timeout` を省略した場合の値を、RAW の種別は 10 ミリ秒、再送する種別は 0 とします。
- 待っても届かない欠番は飛ばし、待たせていたデータを捨てずに順に渡します。受信ウィンドウが満杯になった場合も同じです。
- 欠落した位置では、切断と接続を必ず通知します。順序は、切断、接続、待たせていたデータです。離れた 2 か所以上で欠けた場合は、欠落ごとに通知します。
- 最後のデータが届かないまま相手の終了の知らせ (FIN) が届いた場合も、`reorder_timeout` の時間だけ待ちます。届かなければ、欠落の切断と接続を通知してから、終了の切断を通知します。

### 経緯

- 2026-12-23 03:41: [Q-161](261219-porter-service-reorganization-discussion.md#q-161-片方向の-raw-でも送信中に-ping-を出すか) への対話の補足で、ユーザーが「パケットの追い越しに対しては待ち合わせを導入して対応できるはず。MTU 調整で確率は減ったが、あったほうが良いのではないか。」と指摘しました。
- 2026-12-23 03:41: [Q-164](261219-porter-service-reorganization-discussion.md#q-164-raw-の追い越しへの待ち合わせを既定で有効にするか) で、ユーザーが対話で A (推奨) を選びました。[Q-165](261219-porter-service-reorganization-discussion.md#q-165-待っても欠番が届かないときに待たせていたデータを渡すか) は、「情報の欠落部分で DISCONNECTED-CONNECTED をイベント通知することが条件 (データ イベントと接続切断イベントは順序が守られる認識)」という条件付きの A です。
- 2026-12-23 12:09: 実装の設計で、最後のデータが欠けた場合の扱いが決まっていないことが分かりました。[Q-166](261219-porter-service-reorganization-discussion.md#q-166-最後のデータが届かないまま終了の知らせが届いたときに待つ長さ) (待つ長さ) と [Q-167](261219-porter-service-reorganization-discussion.md#q-167-最後のデータが失われたことを利用側へ知らせるか) (欠落の通知) で、ユーザーが検討用 Markdown で、どちらも A (推奨) を選びました。補足はありません。

## LADR-025 1 対 1 の種別での相手の再起動の通知

### 背景と課題

相手が終了の知らせ (FIN) を送らずに再起動し、監視の期限より前に新しいセッションで送り始めたときの通知が、`unicast_raw_group` と 1 対 1 の種別で異なっていました。

### 得られた事実

- `unicast_raw_group` は切断と接続を通知します。UDP の 1 対 1 の 7 種別 (`unicast`、`multicast`、`broadcast`、`unicast_raw`、`multicast_raw`、`broadcast_raw`、`unicast_bidir`) は何も通知せず、文書にも記載がありませんでした。
- TCP は、相手の再起動で接続が切れます。

### 決定

- UDP の 1 対 1 の 7 種別すべてで、相手の新しいセッションを受け入れたときに、切断と接続を通知します。
- TCP と、N 対 1 のサーバーの動作は変えません。

### 経緯

- 2026-12-23 12:09: [Q-168](261219-porter-service-reorganization-discussion.md#q-168-1-対-1-の種別で相手の再起動を利用側へ通知するか) で、ユーザーが検討用 Markdown で A (推奨) を選びました。補足はありません。

## LADR-026 開けない経路を残す先

### 背景と課題

`unicast_raw_group` で、自局のアドレスがないために開けない経路を、最終仕様は通信記録に残すとしていましたが、実装は診断出力に残していました。受入条件の照合で見つかりました。

### 得られた事実

- 通信記録の形式にあるのは、パケットの記録と集計の記録だけです。専用の設定ファイルがある場合だけ動きます。
- 診断出力は、通信記録の設定がなくても出ます。

### 決定

- 開けない経路は、診断出力に残します。通信記録には残しません。開くときに自局のアドレスがない場合と、開いた後の再試行で候補のアドレスが 2 つ以上見つかった場合の両方に適用します。

### 経緯

- 2026-12-24 10:09: [Q-171](261219-porter-service-reorganization-discussion.md#q-171-開けない経路を残す先) で、ユーザーが対話で A (推奨) を選びました。補足は「通信できていないので通信記録には残せないと思っている」です。
