#include "checksum.h"

uint32_t checksum_add(const uint8_t* data, size_t len, uint32_t sum) {
    size_t i = 0;
    for (; i + 1 < len; i += 2) {
        sum += (uint32_t(data[i]) << 8) | data[i + 1];
        // Fold early so the 32-bit sum cannot overflow on large buffers.
        if (sum & 0x80000000u) sum = (sum & 0xFFFF) + (sum >> 16);
    }
    if (i < len) sum += uint32_t(data[i]) << 8;
    return sum;
}

uint16_t checksum_finish(uint32_t sum) {
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return uint16_t(~sum & 0xFFFF);
}

uint16_t internet_checksum(const uint8_t* data, size_t len) {
    return checksum_finish(checksum_add(data, len, 0));
}

uint16_t tcp_checksum(uint32_t src_ip, uint32_t dst_ip, const uint8_t* segment, size_t len) {
    uint8_t pseudo[12] = {
        uint8_t(src_ip >> 24), uint8_t(src_ip >> 16), uint8_t(src_ip >> 8), uint8_t(src_ip),
        uint8_t(dst_ip >> 24), uint8_t(dst_ip >> 16), uint8_t(dst_ip >> 8), uint8_t(dst_ip),
        0, 6, uint8_t(len >> 8), uint8_t(len),
    };
    uint32_t sum = checksum_add(pseudo, sizeof pseudo, 0);
    sum = checksum_add(segment, len, sum);
    return checksum_finish(sum);
}
