#pragma once

#include <cstddef>
#include <cstdint>

constexpr size_t tcpHeaderLen = 20;
constexpr size_t tcpMssOptionLen = 4;
constexpr uint16_t ourMss = 1460;
constexpr uint16_t ourWindow = 65535;

enum TcpFlag : uint8_t {tcpFin = 0x01,tcpSyn = 0x02,tcpRst = 0x04,tcpPsh = 0x08,tcpAck = 0x10,};

struct TcpInfo {
    uint16_t srcPort = 0;
    uint16_t dstPort = 0;
    uint32_t seq = 0;
    uint32_t ack = 0;
    uint8_t flags = 0;
    uint16_t window = 0;
    int mss = -1; // negative means option absent
    const uint8_t* payload = nullptr;
    size_t payloadLen = 0;
};

size_t buildTcpSegment(uint8_t* out, uint32_t sourceIp, uint32_t destinationIp, const TcpInfo& info);

bool parseTcpSegment(const uint8_t* segment, size_t length, uint32_t sourceIp, uint32_t destinationIp, TcpInfo& info); // fail on a bad checksum
