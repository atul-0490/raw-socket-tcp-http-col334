// ip.h — IPv4 header build and parse (T1, T4). No options, no fragmentation.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

constexpr size_t IPV4_HEADER_LEN = 20;
constexpr uint8_t IPPROTO_TCP_NUM = 6;

// Fields of a received or sent IPv4 header. Addresses are in host order.
struct Ipv4Info {
    uint32_t src = 0;
    uint32_t dst = 0;
    uint8_t ttl = 0;
    uint16_t id = 0;
    uint8_t protocol = 0;
    size_t header_len = 0;  // IHL * 4
    size_t total_len = 0;   // header + payload
};

// Writes a 20-byte IPv4 header (DF set, TTL 64) with its checksum into out.
void build_ipv4_header(uint8_t* out, uint32_t src, uint32_t dst, uint16_t id,
                       uint8_t protocol, size_t payload_len);

// Validates version, lengths and header checksum. Rejects fragments.
// On success fills info; the payload is packet[header_len, total_len).
bool parse_ipv4_header(const uint8_t* packet, size_t len, Ipv4Info& info);

std::string ipv4_to_string(uint32_t ip);

// Parses dotted-quad text. Returns false if it is not a valid IPv4 literal.
bool ipv4_from_string(const std::string& text, uint32_t& ip);
