TEST_SRCS := $(MYAPP_DIR)/prod/libsrc/porter/security/certificate.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/protocol/packet_seal.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/potr_path_event.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/potr_notify.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/infra/potr_send_queue_abort.c
LIBS += mock_porter mock_cplat mock_libc
