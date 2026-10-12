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

    bool ok() const { return socketFd >= 0; }

    bool send(const uint8_t* packet, size_t length, uint32_t destinationIp);

    ssize_t receive(uint8_t* buffer, size_t capacity, int timeoutMs); // zero when nothing arrives

private:
    int socketFd = -1;
};

uint32_t localAddressFor(uint32_t destinationIp); // route lookup sends nothing
