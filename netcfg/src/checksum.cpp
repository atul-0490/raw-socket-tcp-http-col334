#include "checksum.h"

uint32_t checksumAdd(const uint8_t* data, size_t length, uint32_t sum) {
    size_t index = 0;
    for (; index + 1 < length; index += 2) {
        sum += (uint32_t(data[index]) << 8) | data[index + 1];

        if (sum & 0x80000000u) sum = (sum & 0xFFFF) + (sum >> 16); // fold early to avoid overflow
    }
    if (index < length) sum += uint32_t(data[index]) << 8; // odd byte pads high
    return sum;
}

uint16_t checksumFinish(uint32_t sum) {
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return uint16_t(~sum & 0xFFFF);
}

uint16_t internetChecksum(const uint8_t* data, size_t length) {
    return checksumFinish(checksumAdd(data, length, 0));
}

uint16_t tcpChecksum(uint32_t sourceIp, uint32_t destinationIp, const uint8_t* segment, size_t length) {
    uint8_t pseudoHeader[12] = {
        uint8_t(sourceIp >> 24), uint8_t(sourceIp >> 16), uint8_t(sourceIp >> 8), uint8_t(sourceIp),
        uint8_t(destinationIp >> 24), uint8_t(destinationIp >> 16), uint8_t(destinationIp >> 8), uint8_t(destinationIp),
        0, 6, uint8_t(length >> 8), uint8_t(length),
    };
    uint32_t sum = checksumAdd(pseudoHeader, sizeof pseudoHeader, 0);
    sum = checksumAdd(segment, length, sum);
    return checksumFinish(sum);
}
