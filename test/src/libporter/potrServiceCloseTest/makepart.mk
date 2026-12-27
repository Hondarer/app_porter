# テスト対象のソース ファイル
TEST_SRCS := $(MYAPP_DIR)/prod/libsrc/porter/api/potr_service_close.c

LIBS += mock_porter mock_cplat mock_libc

INCDIR += $(MYAPP_DIR)/prod/libsrc/porter/api

ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/potr_handle.c $(MYAPP_DIR)/prod/libsrc/porter/potr_notify.c $(MYAPP_DIR)/prod/libsrc/porter/infra/potr_send_queue_abort.c
INCDIR += $(MYAPP_DIR)/test/include

ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/protocol/packet_seal.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/protocol/packet.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/infra/potr_socket_io.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/infra/potr_result.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/infra/potr_udp_send_refusal.c
