// rawsock.h — one raw IPv4 socket used for both directions.
//
// SOCK_RAW + IPPROTO_TCP with IP_HDRINCL set: we write the whole IPv4 header
// of every packet we send, and we receive a copy of every incoming TCP packet
// (IP header included) for this host. The caller filters by 4-tuple.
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

    // packet is a complete IPv4 packet; dst_ip in host order.
    bool send(const uint8_t* packet, size_t len, uint32_t dst_ip);

    // Waits up to timeout_ms (0 = just poll). Returns the packet length,
    // 0 if nothing arrived in time, or -1 on error.
    ssize_t receive(uint8_t* buf, size_t cap, int timeout_ms);

private:
    int fd_ = -1;
};

// Local address the kernel would use to reach dst_ip (host order), read from a
// connected UDP socket; no packet is sent. 0 on failure.
uint32_t local_address_for(uint32_t dst_ip);
