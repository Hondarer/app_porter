# 複数の局を 1 台で開き、1 パケットの大きさの調整を確かめる結合テスト。実ソケットを使い、porter のソースをテストへ直接リンクする。
# NIC の MTU と、MTU を超えるデータグラムの消失を mock_cplat で模擬し、ネットワーク インターフェイスの構成に頼らずに確かめる。
# Windows では DLL の中の呼び出しを差し替えられないため、porter をリンクしない。テストは Linux だけで動く。
# 複数コンポーネントの結合確認のため TEST_SRCS は指定しない。
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/*.c)
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/api/*.c)
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/infra/*.c)
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/protocol/*.c)
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/security/*.c)
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/thread/*.c)
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/trace/*.c)
LIBS += mock_cplat mock_libc cjson_app ssl_app crypto_app
INCDIR += $(MYAPP_DIR)/prod/libsrc/porter/api
INCDIR += $(MYAPP_DIR)/prod/libsrc/porter/thread
