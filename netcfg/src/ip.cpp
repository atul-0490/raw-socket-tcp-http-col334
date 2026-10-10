#include "ip.h"

#include <arpa/inet.h>

#include "checksum.h"

static void put16(uint8_t* p, uint16_t v) {
    p[0] = uint8_t(v >> 8);
    p[1] = uint8_t(v);
}

static void put32(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v >> 24);
    p[1] = uint8_t(v >> 16);
    p[2] = uint8_t(v >> 8);
    p[3] = uint8_t(v);
}

static uint16_t get16(const uint8_t* p) { return uint16_t((p[0] << 8) | p[1]); }

static uint32_t get32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

void build_ipv4_header(uint8_t* out, uint32_t src, uint32_t dst, uint16_t id,
                       uint8_t protocol, size_t payload_len) {
    out[0] = 0x45;  // version 4, IHL 5 words
    out[1] = 0;     // DSCP/ECN
    put16(out + 2, uint16_t(IPV4_HEADER_LEN + payload_len));
    put16(out + 4, id);
    put16(out + 6, 0x4000);  // DF, offset 0
    out[8] = 64;             // TTL
    out[9] = protocol;
    put16(out + 10, 0);
    put32(out + 12, src);
    put32(out + 16, dst);
    put16(out + 10, internet_checksum(out, IPV4_HEADER_LEN));
}

bool parse_ipv4_header(const uint8_t* packet, size_t len, Ipv4Info& info) {
    if (len < IPV4_HEADER_LEN) return false;
    if ((packet[0] >> 4) != 4) return false;
    size_t header_len = size_t(packet[0] & 0x0F) * 4;
    if (header_len < IPV4_HEADER_LEN || header_len > len) return false;
    size_t total_len = get16(packet + 2);
    if (total_len < header_len || total_len > len) return false;
    if (internet_checksum(packet, header_len) != 0) return false;
    uint16_t frag = get16(packet + 6);
    if ((frag & 0x2000) || (frag & 0x1FFF)) return false;  // MF or non-zero offset

    info.src = get32(packet + 12);
    info.dst = get32(packet + 16);
    info.ttl = packet[8];
    info.id = get16(packet + 4);
    info.protocol = packet[9];
    info.header_len = header_len;
    info.total_len = total_len;
    return true;
}

std::string ipv4_to_string(uint32_t ip) {
    return std::to_string(ip >> 24) + "." + std::to_string((ip >> 16) & 0xFF) + "." +
           std::to_string((ip >> 8) & 0xFF) + "." + std::to_string(ip & 0xFF);
}

bool ipv4_from_string(const std::string& text, uint32_t& ip) {
    in_addr addr{};
    if (inet_pton(AF_INET, text.c_str(), &addr) != 1) return false;
    ip = ntohl(addr.s_addr);
    return true;
}
