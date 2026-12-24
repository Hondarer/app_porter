# テスト対象のソース ファイル
TEST_SRCS := $(MYAPP_DIR)/prod/libsrc/porter/thread/potr_send_thread.c

INCDIR += $(MYAPP_DIR)/prod/libsrc/porter/thread

# 送信キュー、送信ウィンドウ、送信の速さの制限は、送信スレッドとの組み合わせを確かめるため、実物を使う。
ADD_SRCS += \
	$(MYAPP_DIR)/prod/libsrc/porter/infra/potr_send_limiter.c \
	$(MYAPP_DIR)/prod/libsrc/porter/infra/potr_send_queue.c \
	$(MYAPP_DIR)/prod/libsrc/porter/infra/potr_send_queue_abort.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/window.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/packet.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/packet_seal.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/path_group.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/receiver_report.c \
	$(MYAPP_DIR)/prod/libsrc/porter/protocol/seqnum.c

# ライブラリの指定
LIBS += mock_porter mock_cplat mock_libc
