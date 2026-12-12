#include "format.h"

#include <array>

namespace gzip_member {
// Each table advances a byte through one more zero byte of the CRC polynomial.
constexpr auto crcTables() {
    std::array<std::array<uint32_t, 256>, 8> table{};
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t x = i;
        for (auto& row : table) {
            for (unsigned bit = 0; bit < 8; ++bit)
                x = (x >> 1) ^ ((x & 1) ? 0xedb88320u : 0);
            row[i] = x;
        }
    }
    return table;
}

uint32_t crc32(const unsigned char* input, size_t size, uint32_t previous) {
    static constexpr auto table = crcTables();
    uint32_t crc = ~previous;
    size_t i = 0;
    for (; i + 8 <= size; i += 8) {
        const auto* p = input + i;
        crc = table[7][(crc ^ p[0]) & 255] ^ table[6][((crc >> 8) ^ p[1]) & 255] ^
              table[5][((crc >> 16) ^ p[2]) & 255] ^ table[4][(crc >> 24) ^ p[3]] ^
              table[3][p[4]] ^ table[2][p[5]] ^ table[1][p[6]] ^ table[0][p[7]];
    }
    for (; i < size; ++i)
        crc = table[0][(crc ^ input[i]) & 255] ^ (crc >> 8);
    return ~crc;
}

}  // namespace gzip_member
