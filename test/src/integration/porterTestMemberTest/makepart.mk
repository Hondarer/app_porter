# porter-test を 3 つの別プロセスで起動し、GROUP の参加者の操作と表示を確かめる結合テスト。実ソケットと実時間を使う。
# 複数コンポーネントの結合確認のため TEST_SRCS は指定しない。
LIBS   := porter cplat
INCDIR += $(MYAPP_DIR)/test/include
