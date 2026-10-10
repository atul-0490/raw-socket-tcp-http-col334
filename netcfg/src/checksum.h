// checksum.h — Internet checksum (RFC 1071) for IPv4 and TCP headers.
//
// All functions return the checksum as an ordinary number (host order).
// Write it into a header big-endian: high byte first, then low byte.
#pragma once

#include <cstddef>
#include <cstdint>

// Adds the bytes to a running sum as big-endian 16-bit words. An odd final byte
// is treated as the high byte of a word whose low byte is zero.
uint32_t checksum_add(const uint8_t* data, size_t len, uint32_t sum);

// Folds the carries back into 16 bits and returns the one's complement.
uint16_t checksum_finish(uint32_t sum);

// Checksum of a plain buffer (the IPv4 header uses this). Over a header that
// already contains a correct checksum, the result is 0.
uint16_t internet_checksum(const uint8_t* data, size_t len);

// TCP checksum: pseudo-header (src, dst, zero, protocol 6, TCP length) followed
// by the segment. Addresses are in host order. Over a segment that already
// contains a correct checksum, the result is 0.
uint16_t tcp_checksum(uint32_t src_ip, uint32_t dst_ip, const uint8_t* segment, size_t len);
