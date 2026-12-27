#ifndef _IN_TEST_SRC
    #include "potr_send_thread.c"
#endif
#include "potr_send_thread.inject.h"
int test_flush_packed(potr_context *ctx, size_t packed_size)
{
    int refused = 0; /* 拒まれたかどうかは、呼び出し元の試験では使わない。 */

    return flush_packets(ctx, 0U, ctx->send_wire_buf + POTR_PACKET_HEADER_SIZE, 0U, &packed_size, 1U, &refused);
}
