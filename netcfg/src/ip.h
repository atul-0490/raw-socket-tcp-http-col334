#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

constexpr size_t IPV4_HEADER_LEN = 20;
constexpr uint8_t IPPROTO_TCP_NUM = 6;

struct Ipv4Info {
    uint32_t src = 0;
    uint32_t dst = 0;
    uint8_t ttl = 0;
    uint16_t id = 0;
    uint8_t protocol = 0;
    size_t header_len = 0;
    size_t total_len = 0;
};

void build_ipv4_header(uint8_t* out, uint32_t src, uint32_t dst, uint16_t id, uint8_t protocol, size_t payload_len); // twenty bytes then checksum

bool parse_ipv4_header(const uint8_t* packet, size_t len, Ipv4Info& info); // reject bad or fragmented packets

std::string ipv4_to_string(uint32_t ip);

bool ipv4_from_string(const std::string& text, uint32_t& ip);
