#include "rawsock.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cstdio>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

RawSocket::RawSocket() {
    socketFd = socket(AF_INET, SOCK_RAW, IPPROTO_TCP);
    if (socketFd < 0) {
        perror("socket(SOCK_RAW)");
        return;
    }
    int includeHeader = 1; // we supply the ip header
    if (setsockopt(socketFd, IPPROTO_IP, IP_HDRINCL, &includeHeader, sizeof includeHeader) < 0) {
        perror("setsockopt(IP_HDRINCL)");
        close(socketFd);
        socketFd = -1;
        return;
    }

    int bufferBytes = 8 * 1024 * 1024; // big buffer needs root force
    if (setsockopt(socketFd, SOL_SOCKET, SO_RCVBUFFORCE, &bufferBytes, sizeof bufferBytes) < 0)
        setsockopt(socketFd, SOL_SOCKET, SO_RCVBUF, &bufferBytes, sizeof bufferBytes);
}

RawSocket::~RawSocket() {
    if (socketFd >= 0) close(socketFd);
}

bool RawSocket::send(const uint8_t* packet, size_t length, uint32_t destinationIp) {
    sockaddr_in destination{};
    destination.sin_family = AF_INET;
    destination.sin_addr.s_addr = htonl(destinationIp);
    for (;;) {
        ssize_t bytesSent = sendto(socketFd, packet, length, 0, reinterpret_cast<sockaddr*>(&destination), sizeof destination);
        if (bytesSent == ssize_t(length)) return true;
        if (bytesSent < 0 && errno == EINTR) continue;
        return false; // retransmit covers a lost send
    }
}

ssize_t RawSocket::receive(uint8_t* buffer, size_t capacity, int timeoutMs) {
    pollfd pollState{socketFd, POLLIN, 0};
    int pollResult = poll(&pollState, 1, timeoutMs < 0 ? 0 : timeoutMs);
    if (pollResult < 0) return errno == EINTR ? 0 : -1;
    if (pollResult == 0) return 0;
    for (;;) {
        ssize_t bytesRead = recv(socketFd, buffer, capacity, 0);
        if (bytesRead >= 0) return bytesRead;
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) return 0;
        return -1;
    }
}

uint32_t localAddressFor(uint32_t destinationIp) {
    int probe = socket(AF_INET, SOCK_DGRAM, 0);
    if (probe < 0) return 0;
    sockaddr_in destination{};
    destination.sin_family = AF_INET;
    destination.sin_port = htons(9);
    destination.sin_addr.s_addr = htonl(destinationIp);
    uint32_t result = 0;
    if (connect(probe, reinterpret_cast<sockaddr*>(&destination), sizeof destination) == 0) {
        sockaddr_in localName{};
        socklen_t nameLength = sizeof localName;
        if (getsockname(probe, reinterpret_cast<sockaddr*>(&localName), &nameLength) == 0)
            result = ntohl(localName.sin_addr.s_addr);
    }
    close(probe);
    return result;
}
