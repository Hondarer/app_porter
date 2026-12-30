# 認証から実ソケットの送受信までを結合し、OpenSSL は mock の実委譲だけで解決する。
# 時計は、cplat の関数を mock_cplat で包んで進める。Windows では、cplat をリンクすると、模擬ではなく cplat の関数が呼ばれるため、cplat は指定しない。
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/*.c)
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/api/*.c)
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/infra/*.c)
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/protocol/*.c)
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/security/*.c)
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/thread/*.c)
ADD_SRCS += $(wildcard $(MYAPP_DIR)/prod/libsrc/porter/trace/*.c)
LIBS := mock_openssl mock_cplat cjson_app mock_libc
INCDIR += $(MYAPP_DIR)/test/include
INCDIR += $(MYAPP_DIR)/prod/libsrc/porter/api
INCDIR += $(MYAPP_DIR)/prod/libsrc/porter/thread
# ADD_SRCS の認証モジュールにも OpenSSL の差し替えを適用する。
ifdef PLATFORM_WINDOWS
    CFLAGS += /I$(WORKSPACE_DIR)/app/openssl/test/include_override
else
    CFLAGS += -I$(WORKSPACE_DIR)/app/openssl/test/include_override
endif
