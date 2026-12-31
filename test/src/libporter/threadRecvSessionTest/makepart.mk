TEST_SRCS := $(MYAPP_DIR)/prod/libsrc/porter/thread/thread_recv_session.c
INCDIR += $(MYAPP_DIR)/prod/libsrc/porter/thread
LIBS += mock_porter mock_cplat mock_libc
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/thread/thread_recv_slot.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/protocol/packet_seal.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/potr_path_event.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/potr_notify.c
ADD_SRCS += $(MYAPP_DIR)/prod/libsrc/porter/potr_delivery.c
