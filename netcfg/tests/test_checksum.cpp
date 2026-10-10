// tests/test_checksum.cpp — checksum, IPv4 and TCP header tests (not part of the submission).

#include <cstdio>
#include <cstring>

#include "../src/checksum.h"
#include "../src/ip.h"
#include "../src/tcp_segment.h"

static int failures = 0;

static void check(const char* name, unsigned got, unsigned expected) {
    bool ok = got == expected;
    printf("%s %-40s got 0x%04X expected 0x%04X\n", ok ? "PASS" : "FAIL", name, got, expected);
    if (!ok) ++failures;
}

static void check_true(const char* name, bool cond) {
    printf("%s %s\n", cond ? "PASS" : "FAIL", name);
    if (!cond) ++failures;
}

int main() {
    uint8_t ip_header[20] = {0x45, 0x00, 0x00, 0x73, 0x00, 0x00, 0x40, 0x00, 0x40, 0x11,
                             0x00, 0x00, 0xc0, 0xa8, 0x00, 0x01, 0xc0, 0xa8, 0x00, 0xc7};
    check("RFC example IPv4 header", internet_checksum(ip_header, 20), 0xB861);
    ip_header[10] = 0xb8;
    ip_header[11] = 0x61;
    check("same header verifies to 0", internet_checksum(ip_header, 20), 0x0000);
    uint8_t one[1] = {0x01};
    check("single byte 01", internet_checksum(one, 1), 0xFEFF);
    uint8_t ffs[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    check("FF FF FF FF", internet_checksum(ffs, 4), 0x0000);
    check("empty buffer", internet_checksum(nullptr, 0), 0xFFFF);

    // Build an IPv4 + TCP SYN and parse it back.
    uint32_t src = 0x0A0A010A, dst = 0x0A0A030A;  // 10.10.1.10 -> 10.10.3.10
    uint8_t packet[64];
    TcpInfo syn;
    syn.src_port = 62425;
    syn.dst_port = 8000;
    syn.seq = 1000;
    syn.flags = TCP_SYN;
    syn.window = OUR_WINDOW;
    syn.mss = OUR_MSS;
    size_t tcp_len = build_tcp_segment(packet + 20, src, dst, syn);
    build_ipv4_header(packet, src, dst, 301, IPPROTO_TCP_NUM, tcp_len);
    check("SYN segment length", unsigned(tcp_len), 24);

    Ipv4Info ip;
    check_true("IPv4 header parses", parse_ipv4_header(packet, 20 + tcp_len, ip));
    check("IPv4 id", ip.id, 301);
    check("IPv4 ttl", ip.ttl, 64);
    TcpInfo parsed;
    check_true("TCP segment parses", parse_tcp_segment(packet + 20, tcp_len, ip.src, ip.dst, parsed));
    check("TCP MSS option", unsigned(parsed.mss), 1460);
    check("TCP flags", parsed.flags, 0x02);
    check("TCP seq", parsed.seq, 1000);

    // Odd payload length and a corrupted byte.
    const char* text = "GET / HTTP/1.1\r\n\r\n!";
    TcpInfo data;
    data.src_port = 62425;
    data.dst_port = 8000;
    data.seq = 1001;
    data.ack = 5001;
    data.flags = TCP_ACK | TCP_PSH;
    data.window = OUR_WINDOW;
    data.payload = reinterpret_cast<const uint8_t*>(text);
    data.payload_len = strlen(text);
    tcp_len = build_tcp_segment(packet + 20, src, dst, data);
    check_true("odd-length data segment parses",
               parse_tcp_segment(packet + 20, tcp_len, src, dst, parsed) && parsed.mss == -1 &&
                   parsed.payload_len == strlen(text));
    packet[20 + tcp_len - 1] ^= 0x01;
    check_true("corrupted segment is rejected", !parse_tcp_segment(packet + 20, tcp_len, src, dst, parsed));

    printf("%s\n", failures ? "SOME TESTS FAILED" : "ALL TESTS PASSED");
    return failures ? 1 : 0;
}
