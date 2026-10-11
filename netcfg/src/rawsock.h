#pragma once

#include <cstddef>
#include <cstdint>
#include <sys/types.h>

class RawSocket {
public:
    RawSocket();
    ~RawSocket();
    RawSocket(const RawSocket&) = delete;
    RawSocket& operator=(const RawSocket&) = delete;

    bool ok() const { return fd_ >= 0; }

    bool send(const uint8_t* packet, size_t len, uint32_t dst_ip); // one complete ipv4 packet

    ssize_t receive(uint8_t* buf, size_t cap, int timeout_ms); // zero when nothing arrives

private:
    int fd_ = -1;
};

uint32_t local_address_for(uint32_t dst_ip); // route lookup sends nothing
