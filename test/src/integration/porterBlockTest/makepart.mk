# 送信役と受信役を 1 つのプロセスで開き、公開関数だけを使って閉塞と解除を確かめる結合テスト。実ソケットと実時間を使う。
# 複数コンポーネントの結合確認のため TEST_SRCS は指定しない。
LIBS   := porter cplat
INCDIR += $(MYAPP_DIR)/test/include
