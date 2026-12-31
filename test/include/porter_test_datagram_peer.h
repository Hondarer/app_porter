#ifndef PORTER_TEST_DATAGRAM_PEER_H
#define PORTER_TEST_DATAGRAM_PEER_H

#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <porter/porter_const.h>
#include <porter/protocol/packet.h>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

/** ネットワーク バイト オーダーの 2 バイトを読みます。 */
inline uint16_t porter_test_read_uint16(const uint8_t *source)
{
    uint16_t value;

    memcpy(&value, source, sizeof(value));

    return cplat_ntoh16(value);
}

/** 受信役の代わりに、UDP のデータグラムをそのまま受けるソケットです。 */
struct porter_test_datagram_peer
{
    cplat_socket socket = CPLAT_INVALID_SOCKET;
    cplat_ipv4_endpoint sender = {}; /**< 最後に受けたデータグラムの送信元。 */

    ~porter_test_datagram_peer()
    {
        if (socket != CPLAT_INVALID_SOCKET)
        {
            cplat_socket_close(socket);
        }
    }

    bool open(uint16_t port)
    {
        cplat_ipv4_endpoint endpoint = {};
        endpoint.port = cplat_hton16(port);

        return cplat_ipv4_parse("127.0.0.1", &endpoint.address) == CPLAT_OK &&
               cplat_socket_open(CPLAT_SOCKET_UDP, &socket, nullptr) == CPLAT_OK &&
               cplat_socket_bind(socket, &endpoint, nullptr) == CPLAT_OK;
    }

    /** timeout_ms の間に最初に届いた DATA を返します。届かなければ空を返します。ほかの種別は読み捨てます。 */
    std::vector<uint8_t> receiveData(int timeout_ms)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        while (std::chrono::steady_clock::now() < deadline)
        {
            std::vector<uint8_t> datagram(2048U);
            size_t received = 0U;
            if (cplat_socket_wait_readable(socket, cplat_timespan{0, 10000000}, nullptr) == CPLAT_OK &&
                cplat_socket_recvfrom(socket, datagram.data(), datagram.size(), &sender, &received, nullptr) ==
                    CPLAT_OK &&
                received >= POTR_PACKET_HEADER_SIZE &&
                (porter_test_read_uint16(&datagram[POTR_PKT_OFF_FLAGS]) & POTR_FLAG_DATA) != 0U)
            {
                datagram.resize(received);
                return datagram;
            }
        }

        return {};
    }

    /** timeout_ms の間に届いたデータグラムのフラグを、届いた順に返します。until のフラグが届いたら、そこで終えます。 */
    std::vector<unsigned> receiveFlags(int timeout_ms, unsigned until = 0U)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        std::vector<unsigned> flags;

        while (std::chrono::steady_clock::now() < deadline && (flags.empty() || (flags.back() & until) == 0U))
        {
            uint8_t datagram[2048];
            size_t received = 0U;
            if (cplat_socket_wait_readable(socket, cplat_timespan{0, 10000000}, nullptr) == CPLAT_OK &&
                cplat_socket_recvfrom(socket, datagram, sizeof(datagram), &sender, &received, nullptr) == CPLAT_OK &&
                received >= POTR_PACKET_HEADER_SIZE)
            {
                flags.push_back(porter_test_read_uint16(&datagram[POTR_PKT_OFF_FLAGS]));
            }
        }

        return flags;
    }

    /** 受けた DATA の再送を求める NACK を、送信元へ送ります。最大の送出番号には、その DATA の番号を載せます。 */
    bool sendNack(const std::vector<uint8_t> &data)
    {
        std::vector<uint8_t> nack(data.begin(), data.begin() + static_cast<std::ptrdiff_t>(POTR_PACKET_HEADER_SIZE));
        const uint16_t flags = cplat_hton16(POTR_FLAG_NACK);
        const uint16_t payload_size = cplat_hton16(static_cast<uint16_t>(POTR_NACK_PAYLOAD_SIZE));
        uint8_t bitmap[POTR_NACK_BITMAP_SIZE] = {0U};
        size_t sent = 0U;

        memcpy(&nack[POTR_PKT_OFF_ACK_NUM], &data[POTR_PKT_OFF_SEQ_NUM], POTR_PKT_SIZE_ACK_NUM);
        memset(&nack[POTR_PKT_OFF_SEQ_NUM], 0, POTR_PKT_SIZE_SEQ_NUM);
        memcpy(&nack[POTR_PKT_OFF_FLAGS], &flags, sizeof(flags));
        memcpy(&nack[POTR_PKT_OFF_PAYLOAD_SIZE], &payload_size, sizeof(payload_size));
        nack.insert(nack.end(), data.begin() + POTR_PKT_OFF_TX_COUNTER_HIGH,
                    data.begin() + POTR_PKT_OFF_TX_COUNTER_HIGH + POTR_NACK_OFF_BITMAP);
        nack_bitmap_set(bitmap, 0U); /* 求めるのは、受けた DATA の 1 個だけとする。 */
        nack.insert(nack.end(), bitmap, bitmap + sizeof(bitmap));

        return cplat_socket_sendto(socket, nack.data(), nack.size(), &sender, &sent, nullptr) == CPLAT_OK;
    }
};

#endif /* PORTER_TEST_DATAGRAM_PEER_H */
