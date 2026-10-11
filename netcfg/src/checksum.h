#pragma once

#include <cstddef>
#include <cstdint>

uint32_t checksum_add(const uint8_t* data, size_t len, uint32_t sum); // add bytes into running sum

uint16_t checksum_finish(uint32_t sum); // fold carries then complement

uint16_t internet_checksum(const uint8_t* data, size_t len); // checksum over a plain buffer

uint16_t tcp_checksum(uint32_t src_ip, uint32_t dst_ip, const uint8_t* segment, size_t len); // includes the pseudo header
