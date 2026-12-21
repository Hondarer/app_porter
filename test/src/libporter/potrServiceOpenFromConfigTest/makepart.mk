# テスト対象のソース ファイル
TEST_SRCS := \
	$(MYAPP_DIR)/prod/libsrc/porter/api/potr_service_open_from_config.c

# テスト対象が使う、サービス設定の読み込みと、専用ファイルのパスの導出の実装
ADD_SRCS += \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/config_time.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/config_document.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/config_decode.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/config_schema.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/config_check.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/config_member.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/config_report.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/config_trace.c

# インクルード パスの指定
INCDIR += $(MYAPP_DIR)/test/include
INCDIR += $(MYAPP_DIR)/prod/libsrc/porter/api

# ライブラリの指定
LIBS += mock_porter mock_cplat mock_libc cjson_app
