// Single Linux gzip member on standard input, with no name or timestamp.
#include "deflate.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>

namespace {
using gzip_member::Bytes;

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

uint32_t crc32(const Bytes& input) {
    static constexpr auto table = crcTables();
    uint32_t crc = 0xffffffffu;
    size_t i = 0;
    for (; i + 8 <= input.size(); i += 8) {
        const auto* p = input.data() + i;
        crc = table[7][(crc ^ p[0]) & 255] ^ table[6][((crc >> 8) ^ p[1]) & 255] ^
              table[5][((crc >> 16) ^ p[2]) & 255] ^ table[4][(crc >> 24) ^ p[3]] ^
              table[3][p[4]] ^ table[2][p[5]] ^ table[1][p[6]] ^ table[0][p[7]];
    }
    for (; i < input.size(); ++i)
        crc = table[0][(crc ^ input[i]) & 255] ^ (crc >> 8);
    return ~crc;
}

void append32(Bytes& output, uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8)
        output.push_back(static_cast<unsigned char>(value >> shift));
}

Bytes compress(const Bytes& input, int level) {
    const unsigned char flags = level == 1 ? 4 : level == 9 ? 2 : 0;
    Bytes output = {31, 139, 8, 0, 0, 0, 0, 0, flags, 3};
    output.reserve(input.size() / 4 + 32);
    gzip_member::deflate(output, input, level);
    append32(output, crc32(input));
    append32(output, static_cast<uint32_t>(input.size()));
    return output;
}
}  // namespace

int main(int argc, char** argv) {
    int level = 6;
    for (int i = 1; i < argc; ++i) {
        const char* arg = argv[i];
        if (!std::strcmp(arg, "-n") || !std::strcmp(arg, "-c")) continue;
        if (arg[0] == '-' && arg[1] >= '1' && arg[1] <= '9' && !arg[2]) level = arg[1] - '0';
        else {
            std::fprintf(stderr, "usage: rm-gzip [-n] [-c] [-1..-9] < input > output.gz\n");
            return 2;
        }
    }
    try {
        Bytes input;
        constexpr size_t chunk = 65536;
        for (;;) {
            const size_t start = input.size();
            input.resize(start + chunk);
            const size_t got = std::fread(input.data() + start, 1, chunk, stdin);
            if (got < chunk) {
                input.resize(start + got);
                break;
            }
        }
        if (std::ferror(stdin)) return 1;
        auto output = compress(input, level);
        return std::fwrite(output.data(), 1, output.size(), stdout) == output.size() &&
               std::fflush(stdout) == 0 ? 0 : 1;
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "rm-gzip: %s\n", ex.what());
        return 1;
    }
}
