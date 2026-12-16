# テスト対象のソース ファイル
TEST_SRCS := \
	$(MYAPP_DIR)/prod/libsrc/porter/trace/trace_point.c

# テスト対象が使う、パケットの組み立てと封緘の実装
ADD_SRCS += \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/packet.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/packet_seal.c

# インクルード パスの指定
INCDIR += $(MYAPP_DIR)/test/include

# ライブラリの指定
LIBS += mock_porter mock_cplat mock_libc
