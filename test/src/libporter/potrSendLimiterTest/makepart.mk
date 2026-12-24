# テスト対象のソース ファイル
TEST_SRCS := \
	$(MYAPP_DIR)/prod/libsrc/porter/infra/potr_send_limiter.c

# ライブラリの指定
LIBS += mock_cplat mock_libc
