#include "tcp_segment.h"

#include <cstring>

#include "checksum.h"

static void put16(uint8_t* bytes, uint16_t value) {
    bytes[0] = uint8_t(value >> 8);
    bytes[1] = uint8_t(value);
}

static void put32(uint8_t* bytes, uint32_t value) {
    bytes[0] = uint8_t(value >> 24);
    bytes[1] = uint8_t(value >> 16);
    bytes[2] = uint8_t(value >> 8);
    bytes[3] = uint8_t(value);
}

static uint16_t get16(const uint8_t* bytes) { return uint16_t((bytes[0] << 8) | bytes[1]); }

static uint32_t get32(const uint8_t* bytes) { return (uint32_t(bytes[0]) << 24) | (uint32_t(bytes[1]) << 16) | (uint32_t(bytes[2]) << 8) | bytes[3]; }

size_t buildTcpSegment(uint8_t* out, uint32_t sourceIp, uint32_t destinationIp, const TcpInfo& info) {
    size_t headerLength = tcpHeaderLen + (info.mss >= 0 ? tcpMssOptionLen : 0);
    put16(out + 0, info.srcPort);
    put16(out + 2, info.dstPort);
    put32(out + 4, info.seq);
    put32(out + 8, info.ack);
    out[12] = uint8_t((headerLength / 4) << 4);
    out[13] = info.flags;
    put16(out + 14, info.window);
    put16(out + 16, 0); // checksum filled in later
    put16(out + 18, 0); // urgent pointer stays zero
    if (info.mss >= 0) {
        out[20] = 2; // kind field for mss
        out[21] = 4; // length field for mss
        put16(out + 22, uint16_t(info.mss));
    }
    if (info.payloadLen > 0) std::memcpy(out + headerLength, info.payload, info.payloadLen);
    size_t length = headerLength + info.payloadLen;
    put16(out + 16, tcpChecksum(sourceIp, destinationIp, out, length));
    return length;
}

bool parseTcpSegment(const uint8_t* segment, size_t length, uint32_t sourceIp, uint32_t destinationIp, TcpInfo& info) {
    if (length < tcpHeaderLen) return false;
    size_t headerLength = size_t(segment[12] >> 4) * 4;
    if (headerLength < tcpHeaderLen || headerLength > length) return false;
    if (tcpChecksum(sourceIp, destinationIp, segment, length) != 0) return false;

    info.srcPort = get16(segment + 0);
    info.dstPort = get16(segment + 2);
    info.seq = get32(segment + 4);
    info.ack = get32(segment + 8);
    info.flags = segment[13];
    info.window = get16(segment + 14);
    info.mss = -1;
    info.payload = segment + headerLength;
    info.payloadLen = length - headerLength;

    size_t index = tcpHeaderLen;
    while (index < headerLength) {
        uint8_t optionKind = segment[index];
        if (optionKind == 0) break; // end of option list
        if (optionKind == 1) { // skip one nop byte
            ++index;
            continue;
        }
        if (index + 1 >= headerLength) break;
        uint8_t optionLength = segment[index + 1];
        if (optionLength < 2 || index + optionLength > headerLength) break;
        if (optionKind == 2 && optionLength == 4) info.mss = get16(segment + index + 2);
        index += optionLength;
    }
    return true;
}
