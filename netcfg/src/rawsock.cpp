#include "rawsock.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cstdio>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

RawSocket::RawSocket() {
    fd_ = socket(AF_INET, SOCK_RAW, IPPROTO_TCP);
    if (fd_ < 0) {
        perror("socket(SOCK_RAW)");
        return;
    }
    int on = 1;
    if (setsockopt(fd_, IPPROTO_IP, IP_HDRINCL, &on, sizeof on) < 0) {
        perror("setsockopt(IP_HDRINCL)");
        close(fd_);
        fd_ = -1;
        return;
    }
    // Every TCP packet for the host is copied here; a big buffer avoids drops
    // during fast transfers. FORCE needs root and ignores rmem_max.
    int size = 8 * 1024 * 1024;
    if (setsockopt(fd_, SOL_SOCKET, SO_RCVBUFFORCE, &size, sizeof size) < 0)
        setsockopt(fd_, SOL_SOCKET, SO_RCVBUF, &size, sizeof size);
}

RawSocket::~RawSocket() {
    if (fd_ >= 0) close(fd_);
}

bool RawSocket::send(const uint8_t* packet, size_t len, uint32_t dst_ip) {
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = htonl(dst_ip);
    for (;;) {
        ssize_t n = sendto(fd_, packet, len, 0, reinterpret_cast<sockaddr*>(&to), sizeof to);
        if (n == ssize_t(len)) return true;
        if (n < 0 && errno == EINTR) continue;
        // ENOBUFS/EAGAIN: the packet is lost, and retransmission recovers it.
        return false;
    }
}

ssize_t RawSocket::receive(uint8_t* buf, size_t cap, int timeout_ms) {
    pollfd pfd{fd_, POLLIN, 0};
    int r = poll(&pfd, 1, timeout_ms < 0 ? 0 : timeout_ms);
    if (r < 0) return errno == EINTR ? 0 : -1;
    if (r == 0) return 0;
    for (;;) {
        ssize_t n = recv(fd_, buf, cap, 0);
        if (n >= 0) return n;
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) return 0;
        return -1;
    }
}

uint32_t local_address_for(uint32_t dst_ip) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return 0;
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(9);
    to.sin_addr.s_addr = htonl(dst_ip);
    uint32_t result = 0;
    if (connect(fd, reinterpret_cast<sockaddr*>(&to), sizeof to) == 0) {
        sockaddr_in local{};
        socklen_t len = sizeof local;
        if (getsockname(fd, reinterpret_cast<sockaddr*>(&local), &len) == 0)
            result = ntohl(local.sin_addr.s_addr);
    }
    close(fd);
    return result;
}
