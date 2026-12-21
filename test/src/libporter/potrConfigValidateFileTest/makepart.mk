# テスト対象のソース ファイル
TEST_SRCS := \
	$(MYAPP_DIR)/prod/libsrc/porter/api/potr_config_validate_file.c

ADD_SRCS += \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/config_time.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/config_document.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/config_decode.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/config_schema.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/config_check.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/config_member.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/config_report.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/config_trace.c

INCDIR += $(MYAPP_DIR)/test/include

# ライブラリの指定
LIBS += mock_porter mock_cplat mock_libc cjson_app
