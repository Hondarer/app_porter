# テスト対象のソース ファイル
TEST_SRCS := $(MYAPP_DIR)/prod/libsrc/porter/potr_delivery.c

# ライブラリの指定
LIBS += mock_porter mock_cplat mock_libc
