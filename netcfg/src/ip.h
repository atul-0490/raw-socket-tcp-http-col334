#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

constexpr size_t ipv4HeaderLen = 20;
constexpr uint8_t ipprotoTcpNum = 6;

struct Ipv4Info {
    uint32_t src = 0;
    uint32_t dst = 0;
    uint8_t ttl = 0;
    uint16_t id = 0;
    uint8_t protocol = 0;
    size_t headerLen = 0;
    size_t totalLen = 0;
};

void buildIpv4Header(uint8_t* out, uint32_t source, uint32_t destination, uint16_t identification, uint8_t protocol, size_t payloadLength);

bool parseIpv4Header(const uint8_t* packet, size_t length, Ipv4Info& info); // reject bad or fragmented packets

std::string ipv4ToString(uint32_t ip);

bool ipv4FromString(const std::string& text, uint32_t& ip);
