# テスト対象のソース ファイル
TEST_SRCS := $(MYAPP_DIR)/prod/libsrc/porter/thread/thread_recv_fin.c

# TCP の FIN_ACK の組み立ては、mock_porter にない
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/protocol/packet.c

INCDIR += $(MYAPP_DIR)/prod/libsrc/porter/thread

# ライブラリの指定
LIBS += mock_porter mock_cplat mock_libc
