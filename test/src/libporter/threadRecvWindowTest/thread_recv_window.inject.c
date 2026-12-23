#ifndef _IN_TEST_SRC
    #include "thread_recv_window.c"
#endif
#include "thread_recv_window.inject.h"
int test_reorder_gap_ready(thread_recv_slot *slot, const uint32_t nack_num)
{
    return reorder_gap_ready(slot, nack_num);
}
int test_nack_is_duplicate(thread_recv_slot *slot, const uint32_t ack_num)
{
    return nack_is_duplicate(slot, ack_num);
}

void test_slot_send_packet(thread_recv_slot *slot, const potr_packet *packet)
{
    slot_send_packet(slot, packet, 0);
}
void test_slot_retransmit(thread_recv_slot *slot, uint32_t sequence)
{
    potr_packet nack = {0};

    nack.flags = POTR_FLAG_NACK;
    nack.ack_num = sequence;
    slot_retransmit_or_reject(slot, &nack);
}
