#include "ip.h"

#include <arpa/inet.h>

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

static uint32_t get32(const uint8_t* bytes) {
    return (uint32_t(bytes[0]) << 24) | (uint32_t(bytes[1]) << 16) | (uint32_t(bytes[2]) << 8) | bytes[3];
}

void buildIpv4Header(uint8_t* out, uint32_t source, uint32_t destination, uint16_t identification, uint8_t protocol, size_t payloadLength) {
    out[0] = 0x45; // version four no options
    out[1] = 0;
    put16(out + 2, uint16_t(ipv4HeaderLen + payloadLength));
    put16(out + 4, identification);
    put16(out + 6, 0x4000); // dont fragment offset zero
    out[8] = 64;
    out[9] = protocol;
    put16(out + 10, 0);
    put32(out + 12, source);
    put32(out + 16, destination);
    put16(out + 10, internetChecksum(out, ipv4HeaderLen));
}

bool parseIpv4Header(const uint8_t* packet, size_t length, Ipv4Info& info) {
    if (length < ipv4HeaderLen) return false;
    if ((packet[0] >> 4) != 4) return false;
    size_t headerLength = size_t(packet[0] & 0x0F) * 4;
    if (headerLength < ipv4HeaderLen || headerLength > length) return false;
    size_t totalLength = get16(packet + 2);
    if (totalLength < headerLength || totalLength > length) return false;
    if (internetChecksum(packet, headerLength) != 0) return false;
    uint16_t fragmentWord = get16(packet + 6);
    if ((fragmentWord & 0x2000) || (fragmentWord & 0x1FFF)) return false; // drop any fragmented packet

    info.src = get32(packet + 12);
    info.dst = get32(packet + 16);
    info.ttl = packet[8];
    info.id = get16(packet + 4);
    info.protocol = packet[9];
    info.headerLen = headerLength;
    info.totalLen = totalLength;
    return true;
}

std::string ipv4ToString(uint32_t ip) {
    return std::to_string(ip >> 24) + "." + std::to_string((ip >> 16) & 0xFF) + "." + std::to_string((ip >> 8) & 0xFF) + "." + std::to_string(ip & 0xFF);
}

bool ipv4FromString(const std::string& text, uint32_t& ip) {
    in_addr address{};
    if (inet_pton(AF_INET, text.c_str(), &address) != 1) return false;
    ip = ntohl(address.s_addr);
    return true;
}
