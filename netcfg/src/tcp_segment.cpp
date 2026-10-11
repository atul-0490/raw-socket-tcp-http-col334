#include "tcp_segment.h"

#include <cstring>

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

static uint32_t get32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; }

size_t build_tcp_segment(uint8_t* out, uint32_t src_ip, uint32_t dst_ip, const TcpInfo& t) {
    size_t header_len = TCP_HEADER_LEN + (t.mss >= 0 ? TCP_MSS_OPTION_LEN : 0);
    put16(out + 0, t.src_port);
    put16(out + 2, t.dst_port);
    put32(out + 4, t.seq);
    put32(out + 8, t.ack);
    out[12] = uint8_t((header_len / 4) << 4);
    out[13] = t.flags;
    put16(out + 14, t.window);
    put16(out + 16, 0); // checksum filled in later
    put16(out + 18, 0); // urgent pointer stays zero
    if (t.mss >= 0) {
        out[20] = 2; // kind field for mss
        out[21] = 4; // length field for mss
        put16(out + 22, uint16_t(t.mss));
    }
    if (t.payload_len > 0) std::memcpy(out + header_len, t.payload, t.payload_len);
    size_t len = header_len + t.payload_len;
    put16(out + 16, tcp_checksum(src_ip, dst_ip, out, len));
    return len;
}

bool parse_tcp_segment(const uint8_t* segment, size_t len, uint32_t src_ip, uint32_t dst_ip, TcpInfo& t) {
    if (len < TCP_HEADER_LEN) return false;
    size_t header_len = size_t(segment[12] >> 4) * 4;
    if (header_len < TCP_HEADER_LEN || header_len > len) return false;
    if (tcp_checksum(src_ip, dst_ip, segment, len) != 0) return false;

    t.src_port = get16(segment + 0);
    t.dst_port = get16(segment + 2);
    t.seq = get32(segment + 4);
    t.ack = get32(segment + 8);
    t.flags = segment[13];
    t.window = get16(segment + 14);
    t.mss = -1;
    t.payload = segment + header_len;
    t.payload_len = len - header_len;

    size_t i = TCP_HEADER_LEN;
    while (i < header_len) {
        uint8_t kind = segment[i];
        if (kind == 0) break; // end of option list
        if (kind == 1) { // skip one nop byte
            ++i;
            continue;
        }
        if (i + 1 >= header_len) break;
        uint8_t opt_len = segment[i + 1];
        if (opt_len < 2 || i + opt_len > header_len) break;
        if (kind == 2 && opt_len == 4) t.mss = get16(segment + i + 2);
        i += opt_len;
    }
    return true;
}
