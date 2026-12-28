# Windows と WSL の相互接続試験

Windows 上の porter と WSL 上の porter が、同じ構成ファイルの定義で互いに通信できることを確かめる試験です。  
シナリオは 2 つあります。

- `basic`: 認証 2 種 (`psk`、`cert`) と通信種別 6 種の、合わせて 12 組み合わせで、1 件のメッセージが届くことを確かめます。
- `flow-control`: 受信側を遅らせ、連続して送信してもフロー制御が働き、全件が順序どおりに届くことを確かめます。

どちらのシナリオも、sender と receiver の向きを選べます。

## 目的

Windows (MSVC でビルド) と Linux (GCC でビルド) で、次の内容が一致していることを確かめます。

- 暗号化と認証 (PSK、証明書) のメッセージ形式
- UDP (`unicast`、`unicast_bidir`、`unicast_bidir_n1`、`multicast`) と TCP (`tcp`、`tcp_bidir`) のプロトコル
- 構成ファイルの定義の解釈 (アドレス、ポート、マルチキャスト グループ)

## 向き

`--direction` で、sender と receiver の OS を選びます。

Table: 向きの値

| 値 | sender | receiver |
|---|---|---|
| `windows-to-wsl` (既定) | Windows | WSL |
| `wsl-to-windows` | WSL | Windows |
| `both` | 両方を、この順に続けて実行 | |

向きに応じて、設定ファイルの `src` と `dst` のアドレスを入れ替えます。sender 側の OS のアドレスが `src`、receiver 側の OS のアドレスが `dst` です。  
証明書認証では、OS ではなく役割に対応させます。sender の役割の側が `server.pem` と `porter.test` を、receiver の役割の側が `client.pem` と `urn:porter:peer` を使います。  
`basic` の `unicast_bidir` だけは、受信を確認したあとで receiver から sender へも送信します。  
向きとシナリオの組ごとに、サービス ID とポートの範囲をずらします。続けて実行する試験が、同じポートを使い回さないためです。

## 前提

- Windows と WSL の両方で、porter と依存ライブラリ (cplat、cjson、zlib、openssl) を、同じリビジョンのソースからビルド済みであること。プロトコルの版が同じでも、開発中のヘッダーの変更を片側だけが含むと、相手のパケットを解析できずに破棄する場合があります。版 7 のビルドは、版 6 以前のビルドと通信できません。
- リポジトリが Windows 側と WSL 側のそれぞれに存在し、どちらも `app/porter/prod/cbin/` に `porter-test.exe` (Windows) と `porter-test` (WSL) があること。
- スクリプトは Windows 上の Python (3.12 以降) で実行すること。WSL の Python では実行できません。`wsl.exe` を呼び出すためです。
- Windows と WSL が、互いのアドレスで通信できること。Windows ファイアウォールが、`porter-test.exe` の受信と、WSL からの UDP と TCP を許可していること。
- マルチキャストは、WSL 側のアドレスの NIC でグループへ参加します。

## 引数

スクリプトは [bin/interop_matrix.py](../bin/interop_matrix.py) です。環境固有の値は、すべて引数で渡します。

Table: interop_matrix.py の引数

| 引数 | 必須 | 説明 |
|---|---|---|
| `--windows-root` | 必須 | Windows 側のリポジトリ ルート |
| `--wsl-root` | 必須 | WSL 側のリポジトリ ルートの絶対パス |
| `--wsl-distribution` | 必須 | WSL のディストリビューション名 (`wsl.exe -l` で確認できます) |
| `--windows-address` | 必須 | Windows 側のアドレス。WSL から到達できる IPv4 |
| `--wsl-address` | 必須 | WSL 側のアドレス。Windows から到達できる IPv4 |
| `--output-directory` | 任意 | 設定、ログ、`results.json` の出力先。省略時は、一時ディレクトリを新規に作ります |
| `--direction` | 任意 | `windows-to-wsl` (既定)、`wsl-to-windows`、`both` |
| `--scenario` | 任意 | `basic` (既定)、`flow-control` |
| `--burst-count` | 任意 | `flow-control`: `burst` で送る件数。既定は 400 |
| `--burst-bytes` | 任意 | `flow-control`: `burst` の 1 件のバイト数。16 以上 65,535 以下。既定は 16,384 |
| `--recv-delay-ms` | 任意 | `flow-control`: 受信コールバックを 1 件ごとに遅らせる時間 (ms)。既定は 20 |
| `--wait-margin-seconds` | 任意 | `flow-control`: 全件の消費に要する時間 (件数 × 遅れ) に足す待ちの余裕 (秒)。既定は 60 |
| `--burst-nonblocking` | 任意 | `flow-control`: `burst` を非ブロッキングで送り、`POTR_ERR_FULL` を受けて送り直す。省略時は `POTR_SEND_BLOCKING` で送る。UDP の通信種別では、非ブロッキングの連続送信が受信側の OS の受信バッファーをあふれさせ、フロー制御と無関係の欠落と切断が起きることがある |
| `auth/type` (位置引数、複数可) | 任意 | 実行する組み合わせ。省略時は、シナリオの対象すべてを実行します |

組み合わせは `psk/unicast` の形式で指定します。認証は `psk` または `cert`、通信種別は `unicast`、`unicast_bidir`、`unicast_bidir_n1`、`tcp`、`tcp_bidir`、`multicast` です。  
`flow-control` の対象は、`psk/unicast`、`psk/unicast_bidir`、`psk/tcp`、`psk/multicast` の 4 つです。  
絞り込んでも、サービス ID とポートは、全件を実行したときと同じです。

## 実行例

Windows の PowerShell で、リポジトリ ルートから実行します。

```powershell
python app\porter\bin\interop_matrix.py `
    --windows-root D:\repos\c-modernization-kit `
    --wsl-root /home/user/c-modernization-kit `
    --wsl-distribution OracleLinux8-Dev `
    --windows-address 172.28.208.1 `
    --wsl-address 172.28.209.184 `
    --output-directory $env:TEMP\porter-interop
```

2 組み合わせだけ実行する場合は、末尾に追加します。

```powershell
python app\porter\bin\interop_matrix.py ... psk/unicast cert/tcp
```

WSL が sender の向きだけを実行する場合は、`--direction wsl-to-windows` を追加します。

```powershell
python app\porter\bin\interop_matrix.py ... --direction wsl-to-windows psk/unicast
```

フロー制御のシナリオを、両方の向きで実行する場合は、次のようにします。

```powershell
python app\porter\bin\interop_matrix.py ... --scenario flow-control --direction both
```

## 判定方法 (basic)

組み合わせごとに、次の順で実行します。手順中の「WSL」と「Windows」は、`windows-to-wsl` の場合の割り当てです。`wsl-to-windows` では、sender と receiver の OS を入れ替えます。

1. 設定ファイルを、Windows 用と WSL 用の 2 つ生成します。証明書認証では、リポジトリの試験用の証明書 (`app/porter/test/src/libporter/potrAuthTest/data`) を使います。
2. WSL 側で `porter-test receiver` を起動し、`opened successfully` が出るまで待ちます。
3. Windows 側で `porter-test.exe sender` を起動し、同じく開くまで待ちます。開けなかった場合は、`FAIL` (open failed) または `BLOCKED` (open timeout) とします。
4. `unicast_bidir`、`unicast_bidir_n1`、`tcp`、`tcp_bidir` では、WSL のログに接続の確立 (`CONNECTED` または `接続確立`) が出るまで、最大 7 秒待ちます。
5. sender へ `send <トークン>` を入力し、receiver のログにトークンが出れば成功とします。
6. sender が「未接続のため送信できません」で拒否した場合は、1 秒待って送り直します。最大 15 回です。ほかの理由で受信できなかった場合は、送り直さず失敗とします。
7. `unicast_bidir` だけ、手順 5 の成功後に、WSL から Windows へもトークンを送り、Windows のログに出ることを 8 秒以内に確かめます。

すべての判定を満たした組み合わせが `PASS` です。

## 判定方法 (flow-control)

受信側の構成に `flow_control_capacity` を設定し、遅らせた受信側へ `porter-test` の `burst` で連続して送信します。  
`flow_control_capacity` は、receiver の側 (双方向の通信種別では両端) の構成へ設定します。`send_queue_depth` は既定のままです。

設定値と根拠は、次のとおりです。

Table: flow-control の設定値と根拠

| 項目 | 値 | 根拠 |
|---|---|---|
| `flow_control_capacity` | 2 MB (2,097,152 バイト) | 要求のしきい値 (`flow_control_suppress_percent` の既定 80%) は約 1.6 MB。しきい値から容量までの余裕は約 410 KB で、`max_message_size` の既定 (65,535 バイト) 以上であり、構成の検査を満たす |
| `burst` の件数と大きさ | 400 件、各 16,384 バイト (約 6.3 MiB) | 容量の約 3 倍、しきい値の約 4 倍。抑制がなければ、受信側の通知キューが容量を超える量 |
| 受信コールバックの遅れ | 1 件あたり 20 ms | 受信側の消費は約 800 KB/s で、ネットワークの速度より十分に遅い。全件の消費に約 8 秒かかる |
| 待ちの上限 | 件数 × 遅れ + 60 秒 | 抑制と解除の繰り返し (要求の再送周期 200 ms、有効期限 1,000 ms) と、プロセスの起動の揺れを見込む |

組み合わせごとに、次の順で実行します。

1. 設定ファイルを、Windows 用と WSL 用の 2 つ生成します。
2. receiver を `--recv-delay-ms 20` つきで起動し、続けて sender を起動して、どちらも開くまで待ちます。
3. `unicast_bidir` と `tcp` では、receiver のログに接続の確立が出るまで、最大 7 秒待ちます。
4. sender へ `burst 400 16384` を入力します。sender が接続の確立前で拒否した場合 (`BURST_SENT` の `sent=0`、`result=error=-20`) は、1 秒待って送り直します。最大 15 回です。
5. sender の `BURST_SENT` の行と、receiver の `BURST_RESULT` の行を、待ちの上限まで待ちます。

次のすべてを満たした組み合わせが `PASS` です。

- `BURST_SENT` が `sent=<件数>` かつ `result=ok` である。
- `BURST_RESULT` が `received=<件数> expected=<件数> out_of_order=0` である。
- `burst` の開始以後、sender と receiver のログに切断の通知 (`切断検知`) がない。
- 抑制の開始が、トレースに出ている。sender の `flow control suppressed DATA` または receiver の `requested suppression` のどちらかです。
- 抑制の解除が、トレースに出ている。sender の `flow control resumed DATA` または receiver の `resumed (occupancy` のどちらかです。

結果の詳細には、`sent`、`full` (`POTR_ERR_FULL` を受けた回数)、`elapsed_ms`、`received`、`out_of_order`、`disconnects`、`suppressed`、`resumed` を記録します。

## 結果の見方

組み合わせごとに、標準出力へ 1 行を出します。

```text
psk/unicast_bidir: PASS (win_to_wsl=True wsl_to_win=True send_attempts=1)
```

- `win_to_wsl`: Windows から WSL への送信を、WSL が受信したか。
- `wsl_to_win`: WSL から Windows への送信を、Windows が受信したか。`unicast_bidir` 以外は `None` (確認しない) です。
- `send_attempts`: 送信を試みた回数。2 以上は、接続の確立前に拒否されて送り直したことを示します。

`basic` の詳細は、向きに応じて `win_to_wsl` と `wsl_to_win` の名前が入れ替わります。  
向きまたはシナリオが既定と異なる場合、組み合わせの名前の後ろへ `[wsl-to-windows]` や `[flow-control]` を付けます。  
`flow-control` の 1 行は、次の形です。

```text
psk/tcp [flow-control]: PASS (sent=400 full=37 elapsed_ms=9120 received=400 out_of_order=0 disconnects=0 suppressed=True resumed=True)
```

最後に `TOTAL: <成功数>/<実行数> PASS` を出し、すべて成功した場合は終了コード 0、それ以外は 1 を返します。

Table: 結果の状態

| 状態 | 意味 |
|---|---|
| `PASS` | すべての判定を満たした |
| `FAIL` | receiver または sender を開けなかった、または受信できなかった |
| `BLOCKED` | receiver または sender が、制限時間内に開かなかった |
| `ERROR` | 試験の駆動中に例外が起きた (詳細に例外の内容を記録) |

出力先には、次のファイルが残ります。

Table: 出力先のファイル

| ファイル | 内容 |
|---|---|
| `<auth>-<type>-win.json`、`<auth>-<type>-wsl.json` | 各側が読む構成ファイル |
| `<auth>-<type>.log` | 両側の標準出力。行頭の `win:` と `wsl:` で側を区別します |
| `results.json` | 組み合わせごとの `case`、`status`、`detail` |

向きが `windows-to-wsl` 以外、またはシナリオが `basic` 以外の場合、ファイル名の `<auth>-<type>` の後ろへ `-wsl-to-windows` や `-flow-control` を足します。

失敗した場合は、まず該当する `.log` で、receiver と sender の開始と接続のログを確認してください。

## porter-test の書式

相互接続試験は、`porter-test` に送受信を指示します。手作業で通信を確かめる場合も、同じコマンドを使います。

```text
porter-test [-l <level>] [--recv-delay-ms <ms>] [--member-id <id>] [--block-all] [<role> <config_path> <service_id>]
```

Table: porter-test の引数

| 引数 | 内容 |
|---|---|
| `-l <level>` | porter のログの出力レベル。省略すると出力しません |
| `--recv-delay-ms <ms>` | 受信コールバックを 1 件ごとに遅らせる時間 (ms)。0 以上 600,000 以下。既定は 0 |
| `--member-id <id>` | 位置引数で開く参加者の、自局のメンバー ID。省略すると、名簿と自局のアドレスから判定します。`<role>` が `member` 以外の場合と、位置引数を省略した場合は、引数の誤りにします |
| `--block-all` | サービス全体を閉塞した状態で開きます。位置引数と `open` の両方の、このプロセスで開くすべてのサービスに適用します |
| `<role>` | `sender`、`receiver`、`member` のいずれか。`member` は、GROUP の種別 (`unicast_raw_group`) を参加者として開きます |

位置引数を省略した場合は、対話コマンドの `open` でサービスを開きます。

Table: porter-test の対話コマンド

| 書式 | 内容 |
|---|---|
| `open <role> <config_path> <service_id>` | 送信者または受信者として開く |
| `open member <config_path> <service_id> [<member_id>]` | 参加者として開く。`<member_id>` を省略すると、名簿と自局のアドレスから判定する。`--member-id` の値は使わない |
| `close` | サービスを閉じる |
| `send [-c] [-t <peer>] <message>` | テキストを送る |
| `file [-c] [-t <peer>] <path>` | ファイルの内容を送る |
| `burst [-b] [-t <peer>] <count> <bytes>` | 通し番号の付いたメッセージを連続して送る。`<bytes>` は 16 以上 |
| `peers` | 相手の一覧を表示する。参加者の役割で使う |
| `block [<peer>] [<path>]`、`unblock [<peer>] [<path>]` | 閉塞と解除。省略と `*` は、すべての相手またはすべての経路を表す |
| `blocks` | 閉塞の一覧を表示する |
| `connect <peer>` | 相手に接続を求める |
| `renew-key` | グループ鍵を替える。証明書方式の一対多の送信者で使う |
| `log <level>`、`help`、`exit` | ログの出力レベルの変更、コマンドの一覧、終了 |

- `-c` は `--compress`、`-t` は `--to`、`-b` は `--blocking` とも書けます。
- `<peer>` は、名簿の固定の相手ではメンバー ID、範囲の端局では `<member_id>@<address>` です。`block` と `unblock` では、範囲のメンバー ID だけを書くと、その範囲の全局を表します。
- `<path>` は、0 から始まる経路の番号です。
- `-t` は、参加者の役割だけで使えます。省略すると全員に送ります。送信者と受信者の `send` では、`-t` を送信内容の一部として扱います。
- 閉塞、接続、グループ鍵の更新を使える種別と役割は、[API ガイド](api.md) に従います。使えない場合は、結果コードの名前を表示します。

### 参加者の役割での表示

接続、切断、受信の表示に、相手のメンバー ID と `peer_id` を付けます。

```text
[サービス 4001] [メンバー 2 peer_id=1] 接続確立
[サービス 4001] [メンバー 3@192.0.2.30 peer_id=2] 受信 (5 バイト): hello
```

メンバー ID を取得できない相手は、`メンバー ?` と表示します。

`send` と `file` は、送信の後に、相手ごとの結果を表示します。閉塞した相手は全員への送信の対象から外れるため、結果にも表示しません。

```text
送信完了。
  メンバー 2 peer_id=1: POTR_OK
  メンバー 3@192.0.2.30 peer_id=2: POTR_OK
```

`burst` は、送信側が相手ごとの件数を、受信側が送信元ごとの集計を表示します。一部の相手への送信に失敗した場合 (`POTR_ERR_PARTIAL`) も、そこで打ち切ります。

```text
BURST_SENT sent=40 expected=40 full=0 elapsed_ms=2 bytes=64 blocking=0 result=ok
BURST_SENT_PEER member=2 peer_id=1 sent=40 failed=0 last_error=0
```

```text
BURST_RESULT received=40 expected=40 out_of_order=0 member=1 peer_id=1
```

`peers` は、名簿の固定の相手と、接続の通知で認識した範囲の端局を表示します。範囲の端局は、切断した後も一覧に残ります。同じ端局が接続し直すと、古い `peer_id` の行を、新しい `peer_id` の行に替えます。

```text
相手の一覧 (2 件):
  メンバー 2 peer_id=1 切断 path[0]=192.0.2.20
  メンバー 3@192.0.2.30 peer_id=2 接続中 path[0]=192.0.2.30
```

`blocks` は、閉塞した単位ごとに表示します。

```text
閉塞の一覧 (2 件):
  相手=2 経路=*
  相手=3@192.0.2.30 経路=0
```

## 単体テスト

設定の生成 (向きとシナリオを含む)、パスの変換、引数の解析、コマンド ラインの組み立て、`BURST_RESULT` と `BURST_SENT` の行の解析と判定は、プロセスを起動せずに確認できます。Linux でも実行できます。

```bash
PYTHONSAFEPATH=1 python3 -m unittest discover -s app/porter/bin_test -p 'test_*.py'
```
