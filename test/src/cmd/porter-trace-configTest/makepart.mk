TEST_SRCS := $(MYAPP_DIR)/prod/src/cmd/porter-trace-config/porter-trace-config.c
LIBS += porter mock_cplat mock_libc
USE_WRAP_MAIN := 1
