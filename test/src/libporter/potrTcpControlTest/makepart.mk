TEST_SRCS := $(MYAPP_DIR)/prod/libsrc/porter/infra/potr_tcp_control.c
INCDIR += $(MYAPP_DIR)/prod/libsrc/porter/thread
LIBS += mock_porter mock_cplat mock_libc
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/protocol/packet_seal.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/protocol/packet.c
