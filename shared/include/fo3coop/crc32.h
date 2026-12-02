#pragma once
#include <cstddef>
#include <cstdint>

namespace fo3coop {

// CRC-32 (IEEE 802.3, the zip one). Pass the previous result as `crc` to continue a running sum.
uint32_t crc32(const void* data, size_t size, uint32_t crc = 0);

}  // namespace fo3coop
