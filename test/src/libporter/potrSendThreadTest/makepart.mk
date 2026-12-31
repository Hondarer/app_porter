# テスト対象のソース ファイル
TEST_SRCS := $(MYAPP_DIR)/prod/libsrc/porter/thread/potr_send_thread.c

LIBS += mock_porter mock_cplat mock_libc

INCDIR += $(MYAPP_DIR)/prod/libsrc/porter/thread

ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/potr_delivery.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/protocol/packet_seal.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/protocol/packet.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/protocol/path_group.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/protocol/receiver_report.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/protocol/seqnum.c
