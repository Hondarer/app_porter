# 送受信の途中に割り込み、処理の停止、時計の停止、資源の生成の失敗、時刻の取得の失敗を起こす結合テスト。実ソケットを使い、porter のソースをテストへ直接リンクする。
# 割り込みは、porter が呼び出す cplat の関数を mock_cplat で包んで行う。割り込みが要らないテストは porterSendRecvTest に置く。
# Windows では DLL の中の呼び出しを差し替えられないため、porter をリンクしない。
# 複数コンポーネントの結合確認のため TEST_SRCS は指定しない。
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/*.c)
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/api/*.c)
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/infra/*.c)
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/protocol/*.c)
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/security/*.c)
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/thread/*.c)
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/trace/*.c)
LIBS += mock_cplat mock_libc cjson_app ssl_app crypto_app
INCDIR += $(MYAPP_DIR)/test/include
INCDIR += $(MYAPP_DIR)/prod/libsrc/porter/api
INCDIR += $(MYAPP_DIR)/prod/libsrc/porter/thread
