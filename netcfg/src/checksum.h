#pragma once

#include <cstddef>
#include <cstdint>

uint32_t checksumAdd(const uint8_t* data, size_t length, uint32_t sum);

uint16_t checksumFinish(uint32_t sum);

uint16_t internetChecksum(const uint8_t* data, size_t length);

uint16_t tcpChecksum(uint32_t sourceIp, uint32_t destinationIp, const uint8_t* segment, size_t length); // includes the pseudo header
