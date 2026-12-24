# 通信記録の書き出しが遅れた場合の、送出の抑制と再開を確かめる結合テスト。実ソケットを使い、porter のソースをテストへ直接リンクする。
# 書き出しの遅れは、記録ファイルへの書き込みを mock_cplat で待たせて起こし、ファイルの実際の速さに頼らずに確かめる。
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
