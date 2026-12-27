/**
 *******************************************************************************
 *  @file           porter_test_stations.h
 *  @brief          1 つのプロセスで開いた 2 局の送信を、局ごとに見分ける補助です。
 *  @author         Tetsuo Honda
 *  @date           2026/12/25
 *  @version        1.0.0
 *
 *  cplat のソケットの関数を mock_cplat で包み、ソケットと登録を持つ局を記録します。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef PORTER_TEST_STATIONS_H
#define PORTER_TEST_STATIONS_H

#include <testfw.h>
#include <mock_cplat.h>
#include <porter.h>
#include <porter/protocol/packet.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/socket.h>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>

/* 局の番号。TCP では、接続する側を kSender、受け付ける側を kReceiver とする。 */
constexpr int kSender = 0;
constexpr int kReceiver = 1;

/** ソケットと登録を持つ局を記録します。 */
class station_tracker
{
  public:
    /* 記録を消し、これから開くソケットの局を記録するように、mock の既定動作を設定する。 */
    void install(testing::NiceMock<Mock_cplat> &mock)
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            sockets_.clear();
            watches_.clear();
            main_id_ = std::this_thread::get_id();
        }

        ON_CALL(mock, cplat_socket_open(testing::_, testing::_, testing::_))
            .WillByDefault(
                [this](cplat_socket_kind kind, cplat_socket *out, cplat_error *detail)
                {
                    const int ret = delegate_real_cplat_socket_open(kind, out, detail);
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (ret == CPLAT_OK)
                    {
                        /* TCP で、サービスを開いた後に別のスレッドが開くのは、接続する側だけである。 */
                        sockets_[*out] = (std::this_thread::get_id() == main_id_) ? opening_ : kSender;
                    }
                    return ret;
                });
        ON_CALL(mock, cplat_socket_accept(testing::_, testing::_, testing::_, testing::_))
            .WillByDefault(
                [this](cplat_socket sock, cplat_ipv4_endpoint *peer, cplat_socket *out, cplat_error *detail)
                {
                    const int ret = delegate_real_cplat_socket_accept(sock, peer, out, detail);
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (ret == CPLAT_OK)
                    {
                        sockets_[*out] = kReceiver;
                    }
                    return ret;
                });
        ON_CALL(mock, cplat_socket_watch_attach(testing::_, testing::_, testing::_))
            .WillByDefault(
                [this](cplat_socket sock, cplat_socket_watch **watch, cplat_error *detail)
                {
                    const int ret = delegate_real_cplat_socket_watch_attach(sock, watch, detail);
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (ret == CPLAT_OK)
                    {
                        watches_[*watch] = sockets_[sock];
                    }
                    return ret;
                });
    }

    /* これから potr_service_open() で開く局を指定する。 */
    void set_opening(int station)
    {
        std::lock_guard<std::mutex> lock(mutex_);

        opening_ = station;
    }

    /* 登録を持つ局の番号を返す。記録がない場合は -1 を返す。 */
    int station_of(const cplat_socket_watch *watch)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = watches_.find(watch);

        return (found != watches_.end()) ? found->second : -1;
    }

    /* ソケットを持つ局の番号を返す。記録がない場合は -1 を返す。 */
    int station_of_socket(cplat_socket sock)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = sockets_.find(sock);

        return (found != sockets_.end()) ? found->second : -1;
    }

  private:
    std::mutex mutex_;
    std::map<cplat_socket, int> sockets_;
    std::map<const cplat_socket_watch *, int> watches_;
    std::thread::id main_id_;
    int opening_ = kSender;
    int _pad = 0;
};

/** 2 局のハンドルです。テストが途中で終わった場合も、mock を破棄する前に閉じます。 */
struct station_handles
{
    potr_context *values[2] = {nullptr, nullptr};

    station_handles() = default;
    station_handles(const station_handles &) = delete;
    station_handles &operator=(const station_handles &) = delete;

    ~station_handles()
    {
        close(kSender);
        close(kReceiver);
    }

    /* 開いている場合に閉じ、potr_service_close() の戻り値を返す。開いていない場合は POTR_OK を返す。 */
    int close(int station)
    {
        potr_context *handle = values[station];

        values[station] = nullptr;

        return (handle != nullptr) ? potr_service_close(handle) : POTR_OK;
    }
};

/* 送る内容の先頭のパケットの種別を返し、通番を *seq に格納する。ヘッダーより短い場合は 0 を返す。 */
inline uint32_t packet_flags(const void *wire, size_t size, uint32_t *seq)
{
    potr_packet header = {};

    if (size < POTR_PACKET_HEADER_SIZE)
    {
        return 0U;
    }

    std::memcpy(&header, wire, POTR_PACKET_HEADER_SIZE);
    *seq = cplat_ntoh32(header.seq_num);

    return cplat_ntoh16(header.flags);
}

#endif /* PORTER_TEST_STATIONS_H */
