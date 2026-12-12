#pragma once

#include <cstddef>
#include <cstdint>

namespace gzip_member {
constexpr unsigned lengthBase[] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
                                   35,43,51,59,67,83,99,115,131,163,195,227,258};
constexpr unsigned distanceBase[] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,
                                     257,385,513,769,1025,1537,2049,3073,4097,
                                     6145,8193,12289,16385,24577};
constexpr unsigned alphabet[] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
constexpr unsigned lengthExtra(unsigned i) { return i < 8 || i == 28 ? 0 : i / 4 - 1; }
constexpr unsigned distanceExtra(unsigned i) { return i < 4 ? 0 : i / 2 - 1; }

uint32_t crc32(const unsigned char* input, size_t size, uint32_t previous = 0);
}  // namespace gzip_member
