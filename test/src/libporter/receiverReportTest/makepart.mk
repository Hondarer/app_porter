TEST_SRCS := $(MYAPP_DIR)/prod/libsrc/porter/protocol/receiver_report.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/protocol/packet_seal.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/protocol/payload_limit.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/potr_delivery.c
LIBS += mock_porter mock_cplat mock_libc
