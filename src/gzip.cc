// Single-member gzip encoder and decoder for standard input.
#include "codec.h"
#include "format.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>

namespace {
using gzip_member::Bytes;

void append32(Bytes& output, uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8)
        output.push_back(static_cast<unsigned char>(value >> shift));
}

Bytes compress(const Bytes& input, int level) {
    const unsigned char flags = level == 1 ? 4 : level == 9 ? 2 : 0;
    Bytes output = {31, 139, 8, 0, 0, 0, 0, 0, flags, 3};
    output.reserve(input.size() / 4 + 32);
    gzip_member::deflate(output, input, level);
    append32(output, gzip_member::crc32(input.data(), input.size()));
    append32(output, static_cast<uint32_t>(input.size()));
    return output;
}
}  // namespace

int main(int argc, char** argv) {
    int level = 6;
    bool decode = false;
    for (int i = 1; i < argc; ++i) {
        const char* arg = argv[i];
        if (!std::strcmp(arg, "-n") || !std::strcmp(arg, "-c")) continue;
        if (!std::strcmp(arg, "-d") || !std::strcmp(arg, "-dc") || !std::strcmp(arg, "-cd")) {
            decode = true;
            continue;
        }
        if (arg[0] == '-' && arg[1] >= '1' && arg[1] <= '9' && !arg[2]) level = arg[1] - '0';
        else {
            std::fprintf(stderr, "usage: rm-gzip [-n] [-c] [-1..-9] | rm-gzip -dc\n");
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
        if (decode) {
            gzip_member::decompress(input);
            return std::fflush(stdout) == 0 ? 0 : 1;
        }
        auto output = compress(input, level);
        return std::fwrite(output.data(), 1, output.size(), stdout) == output.size() &&
               std::fflush(stdout) == 0 ? 0 : 1;
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "rm-gzip: %s\n", ex.what());
        return 1;
    }
}
