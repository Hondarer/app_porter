TEST_SRCS := \
	$(MYAPP_DIR)/prod/src/cmd/porter-test/porter-test.c \
	$(MYAPP_DIR)/prod/src/cmd/porter-test/porter_test_peers.c
# porter-test の中だけで使うヘッダーを、取り込んだソースから参照する。
INCDIR += $(MYAPP_DIR)/prod/src/cmd/porter-test
# porter-test.c が呼ぶ porter の関数は mock_porter で解決し、共有ライブラリ porter はリンクしない。
# porter を mock_cplat、mock_libc より先に置くと、Linux では共有ライブラリの未解決の参照から
# 不要な mock まで取り込まれ、libcplat 内部の呼び出しと mock の既定の委譲が再帰する。
LIBS += mock_porter mock_cplat mock_libc
USE_WRAP_MAIN := 1
