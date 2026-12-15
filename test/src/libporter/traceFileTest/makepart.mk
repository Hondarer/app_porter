# テスト対象のソース ファイル
TEST_SRCS := \
	$(MYAPP_DIR)/prod/libsrc/porter/trace/trace_file.c

ADD_SRCS += \
	$(MYAPP_DIR)/prod/libsrc/porter/trace/trace_format.c

# ライブラリの指定
LIBS += mock_cplat mock_libc
