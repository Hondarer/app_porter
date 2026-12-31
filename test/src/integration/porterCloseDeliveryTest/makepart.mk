# 複数の局を 1 つのプロセスで開き、再送を行う UDP の送信と、閉じるときの確認を確かめる結合テスト。実ソケットと実時間を使い、porter のソースをテストへ直接リンクする。
# パケットの消失は、OS へ渡す cplat の関数と、OS から受け取る cplat の関数を mock_cplat で包んで起こす。multicast と broadcast でも、受信者ごとに失わせられる。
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
