// tcp_segment.h — TCP header build and parse (T2, T3, T4).
#pragma once

#include <cstddef>
#include <cstdint>

constexpr size_t TCP_HEADER_LEN = 20;
constexpr size_t TCP_MSS_OPTION_LEN = 4;
constexpr uint16_t OUR_MSS = 1460;
constexpr uint16_t OUR_WINDOW = 65535;

enum TcpFlag : uint8_t {
    TCP_FIN = 0x01,
    TCP_SYN = 0x02,
    TCP_RST = 0x04,
    TCP_PSH = 0x08,
    TCP_ACK = 0x10,
};

struct TcpInfo {
    uint16_t src_port = 0;
    uint16_t dst_port = 0;
    uint32_t seq = 0;
    uint32_t ack = 0;
    uint8_t flags = 0;
    uint16_t window = 0;
    int mss = -1;  // MSS option value, or -1 if absent
    const uint8_t* payload = nullptr;
    size_t payload_len = 0;
};

// Writes the TCP header (plus the MSS option if t.mss >= 0) and the payload
// into out, and fills in the checksum. Returns the segment length.
size_t build_tcp_segment(uint8_t* out, uint32_t src_ip, uint32_t dst_ip, const TcpInfo& t);

// Verifies the checksum and header length, reads the MSS option and ignores
// the others. t.payload points into segment.
bool parse_tcp_segment(const uint8_t* segment, size_t len, uint32_t src_ip, uint32_t dst_ip,
                       TcpInfo& t);
