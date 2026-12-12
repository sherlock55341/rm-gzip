#include "codec.h"
#include "format.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace gzip_member {
namespace {
void require(bool valid, const char* message) {
    if (!valid) throw std::runtime_error(message);
}

uint32_t little32(const unsigned char* p) {
    return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t{p[3]} << 24);
}

size_t headerSize(const Bytes& data) {
    require(data.size() >= 18 && data[0] == 31 && data[1] == 139 && data[2] == 8, "bad gzip header");
    const unsigned flags = data[3];
    require(!(flags & 0xe0), "reserved gzip flag");
    size_t pos = 10;
    const size_t end = data.size() - 8;
    if (flags & 4) {
        require(pos + 2 <= end, "missing extra length");
        pos += 2 + (little32(data.data() + pos) & 65535);
        require(pos <= end, "short extra field");
    }
    for (unsigned flag : {8u, 16u}) {
        if (!(flags & flag)) continue;
        while (pos < end && data[pos]) ++pos;
        require(pos < end, "unterminated string");
        ++pos;
    }
    if (flags & 2) {
        require(pos + 2 <= end && ((little32(data.data() + pos) ^ crc32(data.data(), pos)) & 65535) == 0,
                "header checksum mismatch");
        pos += 2;
    }
    return pos;
}

// The eight trailer bytes make a four-byte lookahead safe even at the final
// code. Only consume bits within the compressed body.
class Reader {
    const unsigned char* data;
    size_t position, limit;
public:
    explicit Reader(const Bytes& input)
        : data(input.data()), position(8 * headerSize(input)), limit(8 * (input.size() - 8)) {}
    unsigned peek(unsigned width) const {
        return (little32(data + position / 8) >> (position % 8)) & ((1u << width) - 1);
    }
    void skip(unsigned width) {
        position += width;
        require(position <= limit, "truncated DEFLATE stream");
    }
    unsigned read(unsigned width) {
        unsigned bits = peek(width);
        skip(width);
        return bits;
    }
    void align() { position = (position + 7) & ~size_t{7}; }
    bool done() const { return position == limit; }
};

// A packed entry contains the symbol and the actual number of bits consumed.
// Short codes occupy all entries with the same low bits.
class Decoder {
    unsigned width = 0;
    std::vector<uint16_t> entries;
public:
    Decoder(const unsigned char* lengths, unsigned count, bool allowEmpty = false) {
        unsigned population[16]{}, next[16]{};
        for (unsigned i = 0; i < count; ++i) {
            if (lengths[i]) ++population[lengths[i]];
            width = std::max(width, unsigned(lengths[i]));
        }
        if (!width && allowEmpty) return;
        require(width != 0, "empty code tree");
        for (unsigned i = 1; i <= width; ++i)
            next[i] = (next[i - 1] + population[i - 1]) << 1;
        const unsigned size = 1u << width;
        require(next[width] + population[width] == size || (width == 1 && population[1] == 1),
                "invalid code tree");
        entries.resize(size);
        for (unsigned symbol = 0; symbol < count; ++symbol) {
            const unsigned n = lengths[symbol];
            if (!n) continue;
            unsigned code = next[n]++;
            unsigned reverse = 0;
            for (unsigned k = 0; k < n; ++k, code >>= 1)
                reverse = (reverse << 1) | (code & 1);
            for (unsigned i = reverse; i < size; i += 1u << n)
                entries[i] = static_cast<uint16_t>((symbol << 4) | n);
        }
    }
    unsigned decode(Reader& input) const {
        const unsigned value = width ? entries[input.peek(width)] : 0;
        require(value != 0, "unused code");
        input.skip(value & 15);
        return value >> 4;
    }
};

struct Codes {
    Decoder literals, distances;
};

Codes fixed() {
    std::array<unsigned char, 288> lens{};
    std::fill_n(lens.begin(), 144, 8);
    std::fill_n(lens.begin() + 144, 112, 9);
    std::fill_n(lens.begin() + 256, 24, 7);
    std::fill_n(lens.begin() + 280, 8, 8);
    std::array<unsigned char, 32> distances{};
    distances.fill(5);
    return {Decoder(lens.data(), lens.size()), Decoder(distances.data(), distances.size())};
}

Codes dynamic(Reader& input) {
    const unsigned nl = 257 + input.read(5);
    const unsigned nd = 1 + input.read(5);
    const unsigned nc = 4 + input.read(4);
    require(nl <= 286 && nd <= 30, "reserved alphabet size");
    unsigned char order[19]{};
    for (unsigned i = 0; i < nc; ++i) order[alphabet[i]] = input.read(3);
    const Decoder meta(order, 19);
    Bytes lengths;
    lengths.reserve(nl + nd);
    while (lengths.size() < nl + nd) {
        const unsigned symbol = meta.decode(input);
        if (symbol < 16) {
            lengths.push_back(static_cast<unsigned char>(symbol));
            continue;
        }
        require(symbol != 16 || !lengths.empty(), "missing previous code length");
        const unsigned count = symbol == 16 ? 3 + input.read(2) :
                               symbol == 17 ? 3 + input.read(3) : 11 + input.read(7);
        require(lengths.size() + count <= nl + nd, "code length overflow");
        const unsigned char value = symbol == 16 ? lengths.back() : 0;
        lengths.insert(lengths.end(), count, value);
    }
    require(lengths[256] != 0, "missing end of block");
    return {Decoder(lengths.data(), nl), Decoder(lengths.data() + nl, nd, true)};
}

class Output {
    static constexpr size_t history = 32768;
    std::array<unsigned char, history * 5> buffer;
    size_t start = 0, end = 0;
    uint32_t crc = 0, size = 0;

    void flush() {
        const size_t count = end - start;
        crc = crc32(buffer.data() + start, count, crc);
        require(std::fwrite(buffer.data() + start, 1, count, stdout) == count, "write error");
        size += static_cast<uint32_t>(count);
    }
    void reserve(unsigned count) {
        if (end + count <= buffer.size()) return;
        flush();
        std::memcpy(buffer.data(), buffer.data() + end - history, history);
        start = end = history;
    }
public:
    void literal(unsigned value) {
        reserve(1);
        buffer[end++] = static_cast<unsigned char>(value);
    }
    void copy(unsigned length, unsigned back) {
        require(back <= end, "invalid match distance");
        reserve(length);
        auto* p = buffer.data() + end;
        if (back >= length) std::memcpy(p, p - back, length);
        else if (back == 1) std::memset(p, p[-1], length);
        else {
            // Overlap repeats the newly copied prefix until the match is full.
            unsigned available = back;
            while (length > available) {
                std::memcpy(p, p - available, available);
                p += available;
                length -= available;
                available *= 2;
            }
            std::memcpy(p, p - available, length);
        }
        end = static_cast<size_t>(p - buffer.data()) + length;
    }
    void finish(const unsigned char* trailer) {
        flush();
        require(crc == little32(trailer) && size == little32(trailer + 4), "gzip trailer mismatch");
    }
};

void decodeBlock(Reader& input, Output& output, const Codes& codes) {
    for (;;) {
        const unsigned symbol = codes.literals.decode(input);
        if (symbol < 256) {
            output.literal(symbol);
        } else if (symbol == 256) {
            return;
        } else {
            require(symbol <= 285, "reserved length");
            const unsigned index = symbol - 257;
            const unsigned len = lengthBase[index] + input.read(lengthExtra(index));
            const unsigned d = codes.distances.decode(input);
            require(d < 30, "reserved distance");
            output.copy(len, distanceBase[d] + input.read(distanceExtra(d)));
        }
    }
}
}  // namespace

void decompress(const Bytes& data) {
    Reader input(data);
    Output output;
    bool final;
    do {
        final = input.read(1);
        switch (input.read(2)) {
        case 0: {
            input.align();
            const auto length = input.read(16);
            require((input.read(16) ^ length) == 65535, "bad stored block length");
            for (unsigned i = 0; i < length; ++i) output.literal(input.read(8));
            break;
        }
        case 1: {
            static const Codes codes = fixed();
            decodeBlock(input, output, codes);
            break;
        }
        case 2:
            decodeBlock(input, output, dynamic(input));
            break;
        default:
            throw std::runtime_error("reserved block type");
        }
    } while (!final);
    input.align();
    require(input.done(), "expected one gzip member");
    output.finish(data.data() + data.size() - 8);
}
}  // namespace gzip_member
