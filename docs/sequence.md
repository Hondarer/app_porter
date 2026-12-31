# 通信シーケンス

通信種別と調べたい処理から、対応するシーケンス図を参照してください。  
API の契約は [API ガイド](api.md)、処理を担当する実装は [アーキテクチャー](architecture.md) を参照してください。

## サービスの開始と終了

- [サービス開始 (送信者)](sequence-lifecycle.md#サービス開始-送信者)
- [サービス開始 (受信者)](sequence-lifecycle.md#サービス開始-受信者)
- [サービス終了 (potr_service_close)](sequence-lifecycle.md#サービス終了-potr_service_close)
- [補足: 接続状態の遷移](sequence-lifecycle.md#補足-接続状態の遷移)
- [相手の再起動](sequence-lifecycle.md#相手の再起動)

## UDP のデータ転送と再送

- [正常送受信 (非ブロッキング)](sequence-data.md#正常送受信-非ブロッキング)
- [正常送受信 (ブロッキング)](sequence-data.md#正常送受信-ブロッキング)
- [フラグメント化と結合](sequence-data.md#フラグメント化と結合)
- [NACK による再送](sequence-data.md#nack-による再送)
- [リオーダー バッファー (reorder_timeout > 0)](sequence-data.md#reorder-buffer)
- [REJECT による切断と復帰](sequence-data.md#reject-による切断と復帰)
- [RAW モード: 届かない通番を飛ばす (DATA)](sequence-data.md#raw-モード-届かない通番を飛ばす-data)
- [RAW モード: 末尾の欠落を通知する (PING)](sequence-data.md#raw-モード-末尾の欠落を通知する-ping)

## UDP のヘルス チェック

- [ヘルス チェック (正常疎通)](sequence-health.md#ヘルス チェック-正常疎通)
- [受信報告による片方向の経路把握](sequence-health.md#受信報告による片方向の経路把握)
- [ヘルス チェック タイムアウト](sequence-health.md#ヘルス チェック-タイムアウト)

## GROUP および旧双方向 UDP 通信

- [unicast_raw_group 送受信とピアの寿命 (事前共有鍵方式)](sequence-group.md#unicast_raw_group-送受信とピアの寿命-事前共有鍵方式)
- [unicast_raw_group の切断と再参加](sequence-group.md#unicast_raw_group-の切断と再参加)
- [unicast_raw_group の証明書方式ハンドシェイク](sequence-group.md#unicast_raw_group-の証明書方式ハンドシェイク)
- [unicast_bidir 1:1 双方向通信](sequence-group.md#unicast_bidir-11-双方向通信)
- [unicast_bidir N:1 サーバーでの接続と送受信](sequence-group.md#unicast_bidir-n1-サーバーでの接続と送受信)
- [unicast_bidir N:1 サーバーでの切断](sequence-group.md#unicast_bidir-n1-サーバーでの切断)
- [unicast_bidir ヘルス チェック タイムアウトによる切断検知](sequence-group.md#unicast_bidir-ヘルス チェック-タイムアウトによる切断検知)

## TCP 通信

- [TCP サービス開始 (SENDER)](sequence-tcp.md#tcp-サービス開始-sender)
- [TCP サービス開始 (RECEIVER)](sequence-tcp.md#tcp-サービス開始-receiver)
- [TCP 正常接続・通信・切断](sequence-tcp.md#tcp-正常接続通信切断)
- [TCP SENDER 再起動・自動再接続](sequence-tcp.md#tcp-sender-再起動自動再接続)
- [TCP SENDER 側 PING タイムアウト](sequence-tcp.md#tcp-sender-側-ping-タイムアウト)
- [TCP RECEIVER 側 PING タイムアウト](sequence-tcp.md#tcp-receiver-側-ping-タイムアウト)
- [TCP マルチパス](sequence-tcp.md#tcp-マルチパス)
